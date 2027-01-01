// Prints MIDI notes from the FUN68 (example 08, keys with role midi): note, velocity, time.
//
//   swift tools/midi_monitor.swift 20      # listen 20 s
//
// CoreMIDI needs no permission. Every source whose name contains "FUN68" is connected.
import CoreMIDI
import Foundation

let seconds = CommandLine.arguments.count > 1 ? Double(CommandLine.arguments[1]) ?? 15 : 15
var client = MIDIClientRef()
var port = MIDIPortRef()
MIDIClientCreateWithBlock("fun68-monitor" as CFString, &client, nil)
let start = Date()
MIDIInputPortCreateWithProtocol(client, "in" as CFString, ._1_0, &port) { list, _ in
    let packets = list.unsafeSequence()
    for p in packets {
        let words = withUnsafeBytes(of: p.pointee.words) { Array($0.bindMemory(to: UInt32.self)) }
        for w in words.prefix(Int(p.pointee.wordCount)) {
            let status = UInt8((w >> 16) & 0xF0), note = UInt8((w >> 8) & 0x7F), vel = UInt8(w & 0x7F)
            let t = String(format: "%7.3f", Date().timeIntervalSince(start))
            if status == 0x90 && vel > 0 { print("\(t) s  note on  \(note)  velocity \(vel)") }
            else if status == 0x80 || status == 0x90 { print("\(t) s  note off \(note)") }
            fflush(stdout)
        }
    }
}
var found = 0
for i in 0..<MIDIGetNumberOfSources() {
    let src = MIDIGetSource(i)
    var name: Unmanaged<CFString>?
    MIDIObjectGetStringProperty(src, kMIDIPropertyDisplayName, &name)
    let n = (name?.takeRetainedValue() as String?) ?? "?"
    print("source: \(n)")
    if n.contains("FUN68") {
        MIDIPortConnectSource(port, src, nil)
        found += 1
    }
}
if found == 0 { print("no FUN68 MIDI source"); exit(1) }
RunLoop.current.run(until: Date().addingTimeInterval(seconds))
