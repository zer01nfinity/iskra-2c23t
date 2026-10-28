// The meter's USB CDC serial port: found by its USB ids through IOKit, opened
// raw (termios) and exclusively, so a second program cannot interleave its
// commands with ours.
import Foundation
import IOKit
import IOKit.serial

public enum OpenScopeUSB {
    public static let vendorId = 0x2E3C
    public static let productId = 0x5720
}

public struct SerialPortInfo: Equatable, Sendable {
    public var path: String
    public var vendorId: Int
    public var productId: Int
    public var serial: String

    public var isOpenScope: Bool { vendorId == OpenScopeUSB.vendorId && productId == OpenScopeUSB.productId }
}

public enum SerialPortError: Error, LocalizedError {
    case open(String, Int32)
    case busy(String)
    case configure(Int32)
    case write(Int32)

    public var errorDescription: String? {
        switch self {
        case .open(let p, let e): return "cannot open \(p): \(String(cString: strerror(e)))"
        case .busy(let p): return "\(p) is in use by another program"
        case .configure(let e): return "cannot configure the port: \(String(cString: strerror(e)))"
        case .write(let e): return "write failed: \(String(cString: strerror(e)))"
        }
    }
}

public enum SerialPorts {
    /// Every callout device (/dev/cu.*) with the USB ids of its parent device.
    public static func list() -> [SerialPortInfo] {
        var out: [SerialPortInfo] = []
        guard let matching = IOServiceMatching(kIOSerialBSDServiceValue) else { return out }
        var iterator: io_iterator_t = 0
        guard IOServiceGetMatchingServices(kIOMainPortDefault, matching, &iterator) == KERN_SUCCESS else { return out }
        defer { IOObjectRelease(iterator) }
        while case let service = IOIteratorNext(iterator), service != 0 {
            defer { IOObjectRelease(service) }
            guard let path = IORegistryEntryCreateCFProperty(service, kIOCalloutDeviceKey as CFString,
                                                             kCFAllocatorDefault, 0)?.takeRetainedValue() as? String
            else { continue }
            func parent(_ key: String) -> Any? {
                IORegistryEntrySearchCFProperty(service, kIOServicePlane, key as CFString, kCFAllocatorDefault,
                                                IOOptionBits(kIORegistryIterateRecursively | kIORegistryIterateParents))
            }
            let vid = (parent("idVendor") as? NSNumber)?.intValue ?? 0
            let pid = (parent("idProduct") as? NSNumber)?.intValue ?? 0
            let serial = parent("USB Serial Number") as? String ?? ""
            out.append(SerialPortInfo(path: path, vendorId: vid, productId: pid, serial: serial))
        }
        return out
    }

    public static func findOpenScope() -> SerialPortInfo? {
        list().first { $0.isOpenScope }
    }
}

public final class SerialPort: ByteTransport, @unchecked Sendable {
    public let path: String
    private let lock = NSLock()
    private var fd: Int32 = -1
    private var source: DispatchSourceRead?
    private let queue = DispatchQueue(label: "openscope.serial")
    private var closeHandler: (@Sendable () -> Void)?

    public init(path: String) {
        self.path = path
    }

    public func start(onData: @escaping @Sendable (Data) -> Void, onClose: @escaping @Sendable () -> Void) throws {
        let fd = Darwin.open(path, O_RDWR | O_NOCTTY | O_NONBLOCK)
        guard fd >= 0 else { throw SerialPortError.open(path, errno) }
        if ioctl(fd, TIOCEXCL) != 0 {
            Darwin.close(fd)
            throw SerialPortError.busy(path)
        }
        var t = termios()
        guard tcgetattr(fd, &t) == 0 else {
            let e = errno
            Darwin.close(fd)
            throw SerialPortError.configure(e)
        }
        cfmakeraw(&t)
        cfsetspeed(&t, speed_t(B115200))
        t.c_cflag |= tcflag_t(CLOCAL | CREAD)
        guard tcsetattr(fd, TCSANOW, &t) == 0 else {
            let e = errno
            Darwin.close(fd)
            throw SerialPortError.configure(e)
        }
        // DTR up: the firmware treats a host without DTR as gone.
        var bits: Int32 = TIOCM_DTR | TIOCM_RTS
        _ = ioctl(fd, TIOCMBIS, &bits)
        tcflush(fd, TCIOFLUSH)

        lock.lock()
        self.fd = fd
        closeHandler = onClose
        lock.unlock()

        let src = DispatchSource.makeReadSource(fileDescriptor: fd, queue: queue)
        src.setEventHandler { [weak self] in
            guard let self else { return }
            var buf = [UInt8](repeating: 0, count: 16384)
            let n = Darwin.read(fd, &buf, buf.count)
            if n > 0 {
                onData(Data(buf[0..<n]))
            } else if n == 0 || (errno != EAGAIN && errno != EINTR) {
                self.close()   // unplugged or switched off
            }
        }
        src.resume()
        source = src
    }

    public func write(_ data: Data) throws {
        lock.lock()
        let fd = self.fd
        lock.unlock()
        guard fd >= 0 else { throw LinkError.closed }
        try data.withUnsafeBytes { raw in
            var off = 0
            var spins = 0
            while off < raw.count {
                let n = Darwin.write(fd, raw.baseAddress!.advanced(by: off), raw.count - off)
                if n > 0 {
                    off += n
                } else if n < 0 && (errno == EAGAIN || errno == EINTR) && spins < 200 {
                    spins += 1
                    usleep(2000)
                } else {
                    throw SerialPortError.write(errno)
                }
            }
        }
    }

    public func close() {
        lock.lock()
        let fd = self.fd
        self.fd = -1
        let handler = closeHandler
        closeHandler = nil
        let src = source
        source = nil
        lock.unlock()
        guard fd >= 0 else { return }
        src?.setCancelHandler { Darwin.close(fd) }
        src?.cancel()
        if src == nil { Darwin.close(fd) }
        handler?()
    }

    deinit {
        close()
    }
}
