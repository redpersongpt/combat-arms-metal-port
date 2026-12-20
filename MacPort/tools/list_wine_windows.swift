import CoreGraphics
let list = CGWindowListCopyWindowInfo([.optionAll], kCGNullWindowID) as! [[String: Any]]
for w in list {
  let owner = w[kCGWindowOwnerName as String] as? String ?? ""
  if owner.lowercased().contains("wine") || owner.lowercased().contains("engine") || owner.lowercased().contains("combat") {
    print(w[kCGWindowNumber as String]!, owner, w[kCGWindowName as String] ?? "-", w[kCGWindowBounds as String]!, "layer", w[kCGWindowLayer as String]!, "onscreen", w[kCGWindowIsOnscreen as String] ?? 0)
  }
}
