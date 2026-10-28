// What the app knows about the meter at one moment: shared by the views, the
// menu-bar widget and the local servers (HTTP API, SCPI, MQTT).
import Foundation

public struct DeviceSnapshot: Equatable, Sendable {
    public var connected: Bool
    public var demo: Bool
    public var idn: IDN?
    public var reading: MeterReading?
    public var readingTime: Date?
    public var system: SystemInfo?
    public var screen: String

    public init(connected: Bool = false, demo: Bool = false, idn: IDN? = nil, reading: MeterReading? = nil,
                readingTime: Date? = nil, system: SystemInfo? = nil, screen: String = "") {
        self.connected = connected
        self.demo = demo
        self.idn = idn
        self.reading = reading
        self.readingTime = readingTime
        self.system = system
        self.screen = screen
    }
}
