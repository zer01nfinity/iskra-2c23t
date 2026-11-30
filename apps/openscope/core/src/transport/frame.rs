// Byte framing of the OpenScope remote protocol (docs/REMOTE.md): text
// replies end with "\n"; binary replies are "#<n><len><bytes>\n".
use crate::error::Error;

#[derive(Debug, Default)]
pub struct FrameDecoder {
    buf: Vec<u8>,
    start: usize,
}

impl FrameDecoder {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn len(&self) -> usize {
        self.buf.len() - self.start
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    pub fn first(&self) -> Option<u8> {
        self.buf.get(self.start).copied()
    }

    pub fn push(&mut self, bytes: &[u8]) {
        if self.start > 4096 && self.start * 2 > self.buf.len() {
            self.buf.drain(..self.start);
            self.start = 0;
        }
        self.buf.extend_from_slice(bytes);
    }

    pub fn clear(&mut self) {
        self.buf.clear();
        self.start = 0;
    }

    /// Next "\n"-terminated line without the terminator (and a trailing "\r"),
    /// or None if none is complete yet.
    pub fn take_line(&mut self) -> Option<String> {
        let nl = self.start + self.buf[self.start..].iter().position(|&b| b == b'\n')?;
        let mut end = nl;
        if end > self.start && self.buf[end - 1] == b'\r' {
            end -= 1;
        }
        let text = String::from_utf8_lossy(&self.buf[self.start..end]).into_owned();
        self.start = nl + 1;
        Some(text)
    }

    /// Next binary block; None if incomplete. A text line in its place, or a
    /// malformed header, comes back as an error.
    pub fn take_block(&mut self) -> Option<Result<Vec<u8>, Error>> {
        if self.start >= self.buf.len() {
            return None;
        }
        if self.buf[self.start] != b'#' {
            return self.take_line().map(|l| Err(Error::TextInsteadOfBlock(l)));
        }
        if self.len() < 2 {
            return None;
        }
        let n = self.buf[self.start + 1] as i32 - 0x30;
        if !(1..=9).contains(&n) {
            return Some(self.malformed());
        }
        let n = n as usize;
        if self.len() < 2 + n {
            return None;
        }
        let mut len = 0usize;
        for i in 0..n {
            let d = self.buf[self.start + 2 + i] as i32 - 0x30;
            if !(0..=9).contains(&d) {
                return Some(self.malformed());
            }
            len = len * 10 + d as usize;
        }
        let data_start = self.start + 2 + n;
        let end = data_start + len;
        if self.buf.len() < end + 1 {
            return None;
        }
        let data = self.buf[data_start..end].to_vec();
        self.start = end + usize::from(self.buf[end] == b'\n');
        Some(Ok(data))
    }

    fn malformed(&mut self) -> Result<Vec<u8>, Error> {
        self.clear();
        Err(Error::MalformedHeader)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn lines_and_blocks() {
        let mut d = FrameDecoder::new();
        d.push(b"OK\r\nNE");
        assert_eq!(d.take_line().as_deref(), Some("OK"));
        assert_eq!(d.take_line(), None);
        d.push(b"XT\n");
        assert_eq!(d.take_line().as_deref(), Some("NEXT"));
        // a block arriving in pieces, at every split point
        let block = b"#15hello\n";
        for cut in 0..block.len() {
            let mut e = FrameDecoder::new();
            e.push(&block[..cut]);
            assert!(e.take_block().is_none());
            e.push(&block[cut..]);
            assert_eq!(e.take_block(), Some(Ok(b"hello".to_vec())));
        }
        let mut f = FrameDecoder::new();
        f.push(b"ERR no frame\n");
        assert_eq!(f.take_block(), Some(Err(Error::TextInsteadOfBlock("ERR no frame".into()))));
        let mut g = FrameDecoder::new();
        g.push(b"#x12");
        assert_eq!(g.take_block(), Some(Err(Error::MalformedHeader)));
        assert_eq!(g.len(), 0);
    }
}
