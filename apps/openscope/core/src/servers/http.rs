// A small, strict HTTP/1.1 request parser and response writer for the local
// API: one request per connection, bounded header block and body, no chunked
// bodies.
use super::support::json_string;
use serde::Serialize;
use std::collections::HashMap;

/// One parsed HTTP request.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HttpRequest {
    pub method: String,
    /// The request target as sent ("/api/state?x=1").
    pub target: String,
    /// The path of the target without query or fragment ("/api/state").
    pub path: String,
    /// Header names in lower case; a repeated header keeps its last value.
    pub headers: HashMap<String, String>,
    pub body: Vec<u8>,
}

impl HttpRequest {
    pub fn header(&self, name: &str) -> Option<&str> {
        self.headers.get(&name.to_lowercase()).map(String::as_str)
    }
}

/// Result of feeding the bytes received so far to `parse`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ParseResult {
    /// More bytes are needed. `expect_continue`: the header block is complete
    /// and the client waits for "100 Continue" before sending the body.
    Incomplete {
        expect_continue: bool,
    },
    Complete(HttpRequest),
    /// The request is malformed or too large: answer `status` and close.
    Failure {
        status: u16,
        message: String,
    },
}

fn failure(status: u16, message: &str) -> ParseResult {
    ParseResult::Failure { status, message: message.into() }
}

/// Spaces, tabs and no-break spaces (what Foundation trims as whitespace in
/// the Latin-1 range).
fn is_space(c: char) -> bool {
    c == ' ' || c == '\t' || c == '\u{A0}'
}

/// Parses the request at the start of `buffer`.
pub fn parse(buffer: &[u8], max_header: usize, max_body: usize) -> ParseResult {
    let Some(end) = buffer.windows(4).position(|w| w == b"\r\n\r\n") else {
        return if buffer.len() > max_header {
            failure(431, "header too large")
        } else {
            ParseResult::Incomplete { expect_continue: false }
        };
    };
    if end > max_header {
        return failure(431, "header too large");
    }
    // Latin-1: every byte is one char.
    let head: String = buffer[..end].iter().map(|&b| b as char).collect();
    let mut lines = head.split("\r\n");
    let request_line = lines.next().unwrap_or("");
    let parts: Vec<&str> = request_line.split(' ').collect();
    if parts.len() != 3
        || parts[0].is_empty()
        || parts[1].is_empty()
        || !parts[0].chars().all(|c| c.is_ascii_uppercase() || c == '-')
    {
        return failure(400, "bad request line");
    }
    if parts[2] != "HTTP/1.1" && parts[2] != "HTTP/1.0" {
        return failure(505, "HTTP/1.x only");
    }
    let mut headers = HashMap::new();
    for line in lines {
        let Some(colon) = line.find(':') else { return failure(400, "bad header") };
        let name = &line[..colon];
        if name.is_empty() || name.chars().any(|c| c == ' ' || c == '\t' || !c.is_ascii()) {
            return failure(400, "bad header");
        }
        headers.insert(name.to_lowercase(), line[colon + 1..].trim_matches(is_space).to_string());
    }
    if headers.contains_key("transfer-encoding") {
        return failure(411, "send the body with Content-Length");
    }
    let mut length = 0usize;
    if let Some(cl) = headers.get("content-length") {
        if cl.is_empty() || cl.len() > 9 || !cl.chars().all(|c| c.is_ascii_digit()) {
            return failure(400, "bad Content-Length");
        }
        length = cl.parse().unwrap_or(0);
    }
    if length > max_body {
        return failure(413, "body too large");
    }
    let body_start = end + 4;
    if buffer.len() - body_start < length {
        let expect = headers.get("expect").is_some_and(|e| e.to_lowercase() == "100-continue");
        return ParseResult::Incomplete { expect_continue: expect };
    }
    let target = parts[1].to_string();
    ParseResult::Complete(HttpRequest {
        method: parts[0].into(),
        path: path_of(&target),
        target,
        headers,
        body: buffer[body_start..body_start + length].to_vec(),
    })
}

/// "/a/b?x#y" -> "/a/b"; an absolute-form target ("http://h/a") -> "/a".
pub fn path_of(target: &str) -> String {
    let cut = |s: &str| s[..s.find(['?', '#']).unwrap_or(s.len())].to_string();
    if target.starts_with('/') {
        return cut(target);
    }
    // scheme ":" ["//" authority] path
    if let Some(colon) = target.find(':') {
        let scheme = &target[..colon];
        let valid = scheme.chars().next().is_some_and(|c| c.is_ascii_alphabetic())
            && scheme.chars().all(|c| c.is_ascii_alphanumeric() || "+-.".contains(c));
        if valid {
            let mut rest = &target[colon + 1..];
            if let Some(after) = rest.strip_prefix("//") {
                rest = &after[after.find(['/', '?', '#']).unwrap_or(after.len())..];
            }
            let path = cut(rest);
            return if path.is_empty() { "/".into() } else { path };
        }
    }
    target.to_string()
}

/// An HTTP response with a complete body (the SSE stream is written by hand).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HttpResponse {
    pub status: u16,
    pub content_type: String,
    pub body: Vec<u8>,
}

impl HttpResponse {
    pub fn new(status: u16, content_type: &str, body: Vec<u8>) -> Self {
        HttpResponse { status, content_type: content_type.into(), body }
    }

    /// Compact JSON with sorted keys.
    pub fn json<T: Serialize + ?Sized>(status: u16, value: &T) -> Self {
        Self::new(status, "application/json; charset=utf-8", json_string(value).into_bytes())
    }

    /// `{"error": message}`
    pub fn error(status: u16, message: &str) -> Self {
        Self::json(status, &serde_json::json!({ "error": message }))
    }

    pub fn text(status: u16, text: &str, content_type: &str) -> Self {
        Self::new(status, content_type, text.as_bytes().to_vec())
    }

    pub fn reason(status: u16) -> &'static str {
        match status {
            100 => "Continue",
            200 => "OK",
            400 => "Bad Request",
            401 => "Unauthorized",
            403 => "Forbidden",
            404 => "Not Found",
            408 => "Request Timeout",
            411 => "Length Required",
            413 => "Payload Too Large",
            415 => "Unsupported Media Type",
            431 => "Request Header Fields Too Large",
            500 => "Internal Server Error",
            502 => "Bad Gateway",
            503 => "Service Unavailable",
            505 => "HTTP Version Not Supported",
            _ => "Status",
        }
    }

    /// The bytes on the wire; the connection closes after the body.
    pub fn serialized(&self) -> Vec<u8> {
        let head = format!(
            "HTTP/1.1 {} {}\r\nContent-Type: {}\r\nContent-Length: {}\r\nCache-Control: no-store\r\n\
             X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
            self.status,
            Self::reason(self.status),
            self.content_type,
            self.body.len()
        );
        let mut out = head.into_bytes();
        out.extend_from_slice(&self.body);
        out
    }
}
