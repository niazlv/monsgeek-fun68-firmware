// Counts mouse-move events per second on this Mac: how many reports a mouse really delivers.
// Used with example 08's "jiggle" (the keyboard moves the cursor +1/-1 px over Bluetooth or the dongle).
//
//   swift tools/event_rate.swift 12        # 12 s, one line per second
//
// A listen-only tap on mouse events only: macOS asks for "Input Monitoring" for keyboard events, not for
// mouse moves, so no permission window. Do not touch the trackpad or a mouse meanwhile: every move counts.
import CoreGraphics
import Foundation

var count = 0
let seconds = CommandLine.arguments.count > 1 ? Int(CommandLine.arguments[1]) ?? 10 : 10
let mask = CGEventMask(1 << CGEventType.mouseMoved.rawValue)
let callback: CGEventTapCallBack = { _, _, event, _ in
    count += 1
    return Unmanaged.passUnretained(event)
}
guard let tap = CGEvent.tapCreate(tap: .cgSessionEventTap, place: .tailAppendEventTap, options: .listenOnly,
                                  eventsOfInterest: mask, callback: callback, userInfo: nil) else {
    print("could not create the event tap")
    exit(1)
}
let source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, tap, 0)
CFRunLoopAddSource(CFRunLoopGetCurrent(), source, .commonModes)
CGEvent.tapEnable(tap: tap, enable: true)

var total = 0
var last = 0
var samples: [Int] = []
for second in 1...seconds {
    CFRunLoopRunInMode(.defaultMode, 1.0, false)
    let n = count - last
    last = count
    total += n
    samples.append(n)
    print("second \(second): \(n) mouse events")
    fflush(stdout)
}
let busy = samples.filter { $0 > 0 }
if !busy.isEmpty {
    print("seconds with events: \(busy.count), mean \(busy.reduce(0, +) / busy.count) per second, max \(busy.max()!)")
}
