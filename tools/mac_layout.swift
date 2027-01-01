import Carbon
import Foundation
// FUN68.keylayout: латиница одной раскладки и кириллица другой в одном файле. Кириллица — с «носителем» (правый модификатор).
let a = CommandLine.arguments // выходной файл, id латиницы, id кириллицы, носители через запятую, имя
func src(_ name: String) -> TISInputSource {
    let l = TISCreateInputSourceList(nil, true).takeRetainedValue() as! [TISInputSource]
    guard let s = l.first(where: { Unmanaged<CFString>.fromOpaque(TISGetInputSourceProperty($0, kTISPropertyInputSourceID)).takeUnretainedValue() as String == name }) else { fatalError("нет раскладки \(name)") }
    return s
}
func data(_ s: TISInputSource) -> Data { Unmanaged<CFData>.fromOpaque(TISGetInputSourceProperty(s, kTISPropertyUnicodeKeyLayoutData)).takeUnretainedValue() as Data }
func tr(_ d: Data, _ vk: Int, _ mods: UInt32, _ state: UInt32) -> (String, UInt32) {
    d.withUnsafeBytes { p in
        var dead = state, n = 0; var b = [UniChar](repeating: 0, count: 8)
        let r = UCKeyTranslate(p.bindMemory(to: UCKeyboardLayout.self).baseAddress!, UInt16(vk), UInt16(kUCKeyActionDown), mods, UInt32(LMGetKbdType()), 0, &dead, 8, &n, &b)
        return r != 0 ? ("", 0) : (String(utf16CodeUnits: b, count: n), dead)
    }
}
func esc(_ s: String) -> String { s.unicodeScalars.map { v in v.value < 32 || v.value == 127 || "&<>\"'".unicodeScalars.contains(v) ? String(format: "&#x%04X;", v.value) : String(v) }.joined() }
let lat = data(src(a[2])), cyr = data(src(a[3])), carriers = a[4].split(separator: ","), name = a[5]
var levels: [(Data, UInt32, [String])] = [] // откуда, модификаторы Carbon, строки modifier keys
let S: UInt32 = 2, K: UInt32 = 4, O: UInt32 = 8, C: UInt32 = 1, T: UInt32 = 0x10
var ru: [[String]] = [[], [], [], []]
for c in carriers where c != "caps" { let own = c == "rightShift" ? "shift" : "anyShift"
    ru[0].append("\(c)"); ru[1].append("\(c) \(own)"); ru[2].append("\(c) caps"); ru[3].append("\(c) \(own) caps") }
if carriers == ["caps"] { levels += [(cyr, 0, ["caps"]), (cyr, S, ["caps anyShift"])] } else { for (i, m) in [0, S, K, K | S].enumerated() { levels.append((cyr, m, ru[i])) } }
levels += [(lat, 0, [""]), (lat, S, ["anyShift"]), (lat, O, ["anyOption"]), (lat, O | S, ["anyOption anyShift"]),
           (lat, O | K, ["anyOption caps"]), (lat, O | K | S, ["anyOption anyShift caps"]), (lat, C, ["command caps? anyOption? anyControl?"]),
           (lat, C | S, ["command anyShift caps? anyOption? anyControl?"]), (lat, T, ["anyControl anyShift? caps? anyOption?"])]
if carriers != ["caps"] { levels += [(lat, K, ["caps"]), (lat, K | S, ["anyShift caps"])] }
var dead: [UInt32: String] = [:], order: [UInt32] = []
for (d, m, _) in levels { for vk in 0..<128 { let (_, st) = tr(d, vk, m, 0); if st != 0 && dead[st] == nil { dead[st] = "d\(order.count + 1)"; order.append(st) } } }
var actions: [String: String] = [:], maps = ""
for (i, (d, m, _)) in levels.enumerated() {
    maps += "  <keyMap index=\"\(i)\">\n"
    for vk in 0..<128 {
        let (s, st) = tr(d, vk, m, 0)
        if st != 0 { let id = "dead_\(dead[st]!)"; actions[id] = "<when state=\"none\" next=\"\(dead[st]!)\"/>"; maps += "   <key code=\"\(vk)\" action=\"\(id)\"/>\n"; continue }
        if s.isEmpty { continue }
        var whens = ""
        for q in order { let (t, _) = tr(d, vk, m, q), (term, _) = tr(lat, 49, 0, q); if d == lat && !t.isEmpty && t != term + s && t != s { whens += "<when state=\"\(dead[q]!)\" output=\"\(esc(t))\"/>" } }
        if whens.isEmpty { maps += "   <key code=\"\(vk)\" output=\"\(esc(s))\"/>\n" }
        else { let id = "k_" + s.unicodeScalars.map { String($0.value, radix: 16) }.joined(separator: "_"); actions[id] = "<when state=\"none\" output=\"\(esc(s))\"/>" + whens; maps += "   <key code=\"\(vk)\" action=\"\(id)\"/>\n" }
    }
    maps += "  </keyMap>\n"
}
var x = "<?xml version=\"1.1\" encoding=\"UTF-8\"?>\n<!DOCTYPE keyboard SYSTEM \"file://localhost/System/Library/DTDs/KeyboardLayout.dtd\">\n"
x += "<!-- made by tools/mac_layout.swift: \(a[2]) + \(a[3]) with \(a[4]) -->\n<keyboard group=\"126\" id=\"-\(19000 + abs(name.utf8.reduce(7) { ($0 * 31 + Int($1)) % 9000 }))\" name=\"\(name)\" maxout=\"4\">\n <layouts><layout first=\"0\" last=\"255\" modifiers=\"m\" mapSet=\"s\"/></layouts>\n <modifierMap id=\"m\" defaultIndex=\"\(levels.firstIndex { $0.2 == [""] }!)\">\n"
for (i, l) in levels.enumerated() { x += "  <keyMapSelect mapIndex=\"\(i)\">" + l.2.map { "<modifier keys=\"\($0)\"/>" }.joined() + "</keyMapSelect>\n" }
x += " </modifierMap>\n <keyMapSet id=\"s\">\n" + maps + " </keyMapSet>\n <actions>\n"
for (k, v) in actions.sorted(by: { $0.key < $1.key }) { x += "  <action id=\"\(k)\">\(v)</action>\n" }
x += " </actions>\n <terminators>" + order.map { "<when state=\"\(dead[$0]!)\" output=\"\(esc(tr(lat, 49, 0, $0).0))\"/>" }.joined() + "</terminators>\n</keyboard>\n"
try! x.write(toFile: a[1], atomically: true, encoding: .utf8)
print("клавиш-действий", actions.count, "мёртвых", order.count)
