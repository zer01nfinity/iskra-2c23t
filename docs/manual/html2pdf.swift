// Renders docs/manual/manual.html to an A4 PDF with WebKit and stamps the
// footer (title + page numbers) with PDFKit:
//   make manual   (or: swift docs/manual/html2pdf.swift manual.html out.pdf "footer")
import AppKit
import PDFKit
import WebKit

let args = CommandLine.arguments
guard args.count >= 3 else {
    FileHandle.standardError.write(Data("usage: html2pdf <in.html> <out.pdf> [footer]\n".utf8))
    exit(2)
}
let input = URL(fileURLWithPath: args[1]).standardizedFileURL
let output = URL(fileURLWithPath: args[2]).standardizedFileURL
let footer = args.count > 3 ? args[3] : ""
let a4 = NSSize(width: 595.28, height: 841.89)

final class Printer: NSObject, WKNavigationDelegate {
    let web: WKWebView
    let window: NSWindow
    let raw = FileManager.default.temporaryDirectory.appendingPathComponent("manual-\(UUID().uuidString).pdf")

    override init() {
        let config = WKWebViewConfiguration()
        config.preferences.shouldPrintBackgrounds = true
        // CSS width of the A4 text block (210 − 30 mm at 96 dpi)
        web = WKWebView(frame: NSRect(x: 0, y: 0, width: 680, height: 1000), configuration: config)
        window = NSWindow(contentRect: web.frame, styleMask: [.borderless], backing: .buffered, defer: false)
        window.contentView = web
        super.init()
        web.navigationDelegate = self
        web.loadFileURL(input, allowingReadAccessTo: input.deletingLastPathComponent().deletingLastPathComponent())
    }

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        // images and web fonts settle a moment after "finish"
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { self.print() }
    }

    func webView(_ webView: WKWebView, didFail navigation: WKNavigation!, withError error: Error) {
        fail(error.localizedDescription)
    }

    func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) {
        fail(error.localizedDescription)
    }

    func print() {
        let info = NSPrintInfo()
        info.paperSize = a4
        // the manual's @page margins (WebKit printing does not apply them): 16 / 15 / 18 / 15 mm
        let mm = 72 / 25.4
        info.topMargin = 16 * mm
        info.rightMargin = 15 * mm
        info.bottomMargin = 18 * mm
        info.leftMargin = 15 * mm
        info.horizontalPagination = .fit
        info.verticalPagination = .automatic
        info.isHorizontallyCentered = false
        info.isVerticallyCentered = false
        info.jobDisposition = .save
        info.dictionary()[NSPrintInfo.AttributeKey.jobSavingURL] = raw
        let op = web.printOperation(with: info)
        op.showsPrintPanel = false
        op.showsProgressPanel = false
        op.view?.frame = web.bounds
        op.runModal(for: window, delegate: self, didRun: #selector(printed(_:success:context:)), contextInfo: nil)
    }

    @objc func printed(_ op: NSPrintOperation, success: Bool, context: UnsafeMutableRawPointer?) {
        guard success, let doc = PDFDocument(url: raw) else { return fail("printing failed") }
        let total = doc.pageCount
        let attrs: [NSAttributedString.Key: Any] = [
            .font: NSFont(name: "Helvetica", size: 7.5) ?? NSFont.systemFont(ofSize: 7.5),
            .foregroundColor: NSColor(calibratedRed: 0.54, green: 0.58, blue: 0.62, alpha: 1),
        ]
        for i in 0..<total {
            guard let page = doc.page(at: i) else { continue }
            let box = page.bounds(for: .mediaBox)
            if i > 0 {   // the cover has no footer
                for (text, alignRight) in [(footer, false), ("\(i + 1) / \(total)", true)] where !text.isEmpty {
                    let a = PDFAnnotation(bounds: NSRect(x: alignRight ? box.maxX - 42.5 - 80 : 42.5, y: 14, width: alignRight ? 80 : 360, height: 12),
                                          forType: .freeText, withProperties: nil)
                    a.contents = text
                    a.font = attrs[.font] as? NSFont
                    a.fontColor = attrs[.foregroundColor] as? NSColor
                    a.color = .clear
                    a.alignment = alignRight ? .right : .left
                    a.border = PDFBorder()
                    a.border?.lineWidth = 0
                    page.addAnnotation(a)
                }
            }
        }
        guard doc.write(to: output) else { return fail("cannot write \(output.path)") }
        try? FileManager.default.removeItem(at: raw)
        let kb = ((try? FileManager.default.attributesOfItem(atPath: output.path)[.size] as? Int) ?? 0) / 1024
        Swift.print("\(output.path) (\(total) pages, \(kb) KB)")
        exit(0)
    }

    func fail(_ why: String) {
        FileHandle.standardError.write(Data("html2pdf: \(why)\n".utf8))
        exit(1)
    }
}

let app = NSApplication.shared
app.setActivationPolicy(.prohibited)
let printer = Printer()
app.run()
