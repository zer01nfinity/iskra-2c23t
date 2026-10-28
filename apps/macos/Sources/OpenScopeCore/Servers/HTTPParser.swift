// A small, strict HTTP/1.1 request parser and response writer for the local
// API: one request per connection, bounded header block and body, no chunked
// bodies.
import Foundation

/// One parsed HTTP request.
public struct HTTPRequest: Equatable, Sendable {
    public var method: String
    /// The request target as sent ("/api/state?x=1").
    public var target: String
    /// The path of the target without query or fragment ("/api/state").
    public var path: String
    /// Header names in lower case; a repeated header keeps its last value.
    public var headers: [String: String]
    public var body: Data

    public func header(_ name: String) -> String? { headers[name.lowercased()] }
}

/// Result of feeding the bytes received so far to `HTTPRequestParser.parse`.
public enum HTTPParseResult: Equatable, Sendable {
    /// More bytes are needed. `expectContinue`: the header block is complete
    /// and the client waits for "100 Continue" before sending the body.
    case incomplete(expectContinue: Bool)
    case complete(HTTPRequest)
    /// The request is malformed or too large: answer `status` and close.
    case failure(status: Int, message: String)
}

public enum HTTPRequestParser {
    /// Parses the request at the start of `buffer`.
    public static func parse(_ buffer: Data, maxHeader: Int = 16384, maxBody: Int = 4096) -> HTTPParseResult {
        let terminator = Data("\r\n\r\n".utf8)
        guard let end = buffer.range(of: terminator) else {
            return buffer.count > maxHeader ? .failure(status: 431, message: "header too large")
                                            : .incomplete(expectContinue: false)
        }
        let headerBytes = buffer[buffer.startIndex..<end.lowerBound]
        if headerBytes.count > maxHeader { return .failure(status: 431, message: "header too large") }
        // Latin-1 never fails and keeps every byte.
        guard let head = String(data: headerBytes, encoding: .isoLatin1) else {
            return .failure(status: 400, message: "bad request")
        }
        var lines = head.components(separatedBy: "\r\n")
        let requestLine = lines.removeFirst()
        let parts = requestLine.split(separator: " ", omittingEmptySubsequences: false).map(String.init)
        guard parts.count == 3, !parts[0].isEmpty, !parts[1].isEmpty,
              parts[0].allSatisfy({ $0.isASCII && ($0.isUppercase || $0 == "-") }) else {
            return .failure(status: 400, message: "bad request line")
        }
        guard parts[2] == "HTTP/1.1" || parts[2] == "HTTP/1.0" else {
            return .failure(status: 505, message: "HTTP/1.x only")
        }
        var headers: [String: String] = [:]
        for line in lines {
            guard let colon = line.firstIndex(of: ":") else { return .failure(status: 400, message: "bad header") }
            let name = line[..<colon]
            guard !name.isEmpty, !name.contains(where: { $0 == " " || $0 == "\t" || !$0.isASCII }) else {
                return .failure(status: 400, message: "bad header")
            }
            headers[name.lowercased()] = line[line.index(after: colon)...].trimmingCharacters(in: .whitespaces)
        }
        if headers["transfer-encoding"] != nil {
            return .failure(status: 411, message: "send the body with Content-Length")
        }
        var length = 0
        if let cl = headers["content-length"] {
            guard !cl.isEmpty, cl.count <= 9, cl.allSatisfy({ $0.isASCII && $0.isNumber }), let n = Int(cl) else {
                return .failure(status: 400, message: "bad Content-Length")
            }
            length = n
        }
        if length > maxBody { return .failure(status: 413, message: "body too large") }
        let bodyStart = end.upperBound
        let available = buffer.endIndex - bodyStart
        if available < length {
            return .incomplete(expectContinue: headers["expect"]?.lowercased() == "100-continue")
        }
        let target = parts[1]
        return .complete(HTTPRequest(method: parts[0], target: target, path: path(of: target), headers: headers,
                                     body: Data(buffer[bodyStart..<(bodyStart + length)])))
    }

    /// "/a/b?x#y" -> "/a/b"; an absolute-form target ("http://h/a") -> "/a".
    static func path(of target: String) -> String {
        if target.hasPrefix("/") {
            let cut = target.firstIndex(where: { $0 == "?" || $0 == "#" }) ?? target.endIndex
            return String(target[..<cut])
        }
        if let url = URL(string: target), url.scheme != nil {
            return url.path.isEmpty ? "/" : url.path
        }
        return target
    }
}

/// An HTTP response with a complete body (the SSE stream is written by hand).
public struct HTTPResponse: Equatable, Sendable {
    public var status: Int
    public var contentType: String
    public var body: Data

    public init(status: Int, contentType: String = "application/json; charset=utf-8", body: Data) {
        self.status = status
        self.contentType = contentType
        self.body = body
    }

    static func json<T: Encodable>(_ status: Int, _ value: T) -> HTTPResponse {
        HTTPResponse(status: status, body: jsonData(value))
    }

    static func error(_ status: Int, _ message: String) -> HTTPResponse {
        json(status, ["error": message])
    }

    static func text(_ status: Int, _ text: String, type: String = "text/plain; charset=utf-8") -> HTTPResponse {
        HTTPResponse(status: status, contentType: type, body: Data(text.utf8))
    }

    static func reason(_ status: Int) -> String {
        switch status {
        case 100: return "Continue"
        case 200: return "OK"
        case 400: return "Bad Request"
        case 401: return "Unauthorized"
        case 403: return "Forbidden"
        case 404: return "Not Found"
        case 408: return "Request Timeout"
        case 411: return "Length Required"
        case 413: return "Payload Too Large"
        case 415: return "Unsupported Media Type"
        case 431: return "Request Header Fields Too Large"
        case 500: return "Internal Server Error"
        case 502: return "Bad Gateway"
        case 503: return "Service Unavailable"
        case 505: return "HTTP Version Not Supported"
        default: return "Status"
        }
    }

    /// The bytes on the wire; the connection closes after the body.
    public var serialized: Data {
        var head = "HTTP/1.1 \(status) \(HTTPResponse.reason(status))\r\n"
        head += "Content-Type: \(contentType)\r\n"
        head += "Content-Length: \(body.count)\r\n"
        head += "Cache-Control: no-store\r\n"
        head += "X-Content-Type-Options: nosniff\r\n"
        head += "Connection: close\r\n\r\n"
        var out = Data(head.utf8)
        out.append(body)
        return out
    }
}
