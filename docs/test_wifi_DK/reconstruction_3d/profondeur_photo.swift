// Profondeur à partir d'UNE photo (estimation monoculaire), avec Depth Anything V2 Small en Core ML.
// Modèle : huggingface.co/apple/coreml-depth-anything-v2-small (Apache 2.0, 49,8 Mo, non versionné ici).
// Compiler : swiftc -O profondeur_photo.swift -o profondeur_photo
// Lancer   : ./profondeur_photo <modele.mlpackage> <dossier de sortie> photo1.png [photo2.png ...]
// Sortie : photo à gauche, profondeur RELATIVE à droite (rouge = proche, bleu = loin), sans échelle.
import Foundation
import CoreML
import Vision
import AppKit

let a = CommandLine.arguments
guard a.count >= 4 else { print("usage : profondeur_photo <modele.mlpackage> <sortie> photo..."); exit(2) }
let sortie = URL(fileURLWithPath: a[2], isDirectory: true)
try FileManager.default.createDirectory(at: sortie, withIntermediateDirectories: true)
let t0 = Date()
let compile = try MLModel.compileModel(at: URL(fileURLWithPath: a[1]))
let modele = try VNCoreMLModel(for: MLModel(contentsOf: compile))
print(String(format: "modèle chargé en %.1f s", Date().timeIntervalSince(t0)))

func couleur(_ x: Float) -> (UInt8, UInt8, UInt8) {     // 1 = proche = rouge, 0 = loin = bleu
    let t = max(0, min(1, 1 - x)) * 255
    return t < 128 ? (255, UInt8(min(255, t * 2)), 0) : (UInt8(255 - (t - 128) * 2), UInt8(255 - (t - 128) * 2), UInt8(min(255, (t - 128) * 2)))
}

for chemin in a[3...] {
    guard let im = NSImage(contentsOfFile: chemin), let cg = im.cgImage(forProposedRect: nil, context: nil, hints: nil) else {
        print("illisible : \(chemin)"); continue }
    let req = VNCoreMLRequest(model: modele); req.imageCropAndScaleOption = .scaleFill
    let t1 = Date()
    try VNImageRequestHandler(cgImage: cg).perform([req])
    let ms = Date().timeIntervalSince(t1) * 1000
    guard let buf = (req.results?.first as? VNPixelBufferObservation)?.pixelBuffer else { print("pas de sortie"); continue }
    CVPixelBufferLockBaseAddress(buf, .readOnly)
    let w = CVPixelBufferGetWidth(buf), h = CVPixelBufferGetHeight(buf), pas = CVPixelBufferGetBytesPerRow(buf)
    let base = CVPixelBufferGetBaseAddress(buf)!, fmt = CVPixelBufferGetPixelFormatType(buf)
    var v = [Float](repeating: 0, count: w * h)
    for y in 0..<h { for x in 0..<w {
        let p = base + y * pas
        switch fmt {
        case kCVPixelFormatType_OneComponent16Half: v[y * w + x] = Float(p.assumingMemoryBound(to: Float16.self)[x])
        case kCVPixelFormatType_OneComponent32Float: v[y * w + x] = p.assumingMemoryBound(to: Float.self)[x]
        case kCVPixelFormatType_OneComponent8: v[y * w + x] = Float(p.assumingMemoryBound(to: UInt8.self)[x])
        default: print("format de sortie inconnu \(fmt)"); exit(1)
        } } }
    CVPixelBufferUnlockBaseAddress(buf, .readOnly)
    let mn = v.min()!, mx = v.max()!
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: w, pixelsHigh: h, bitsPerSample: 8, samplesPerPixel: 3,
                               hasAlpha: false, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: w * 3, bitsPerPixel: 24)!
    for i in 0..<(w * h) { let c = couleur((v[i] - mn) / max(mx - mn, 1e-6))
        rep.bitmapData![i * 3] = c.0; rep.bitmapData![i * 3 + 1] = c.1; rep.bitmapData![i * 3 + 2] = c.2 }
    let out = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 1608, pixelsHigh: 600, bitsPerSample: 8, samplesPerPixel: 4,
                               hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: out)
    im.draw(in: NSRect(x: 0, y: 0, width: 800, height: 600)); rep.draw(in: NSRect(x: 808, y: 0, width: 800, height: 600))
    NSGraphicsContext.current?.flushGraphics()
    let f = sortie.appendingPathComponent(URL(fileURLWithPath: chemin).deletingPathExtension().lastPathComponent + "_profondeur.png")
    try out.representation(using: .png, properties: [:])!.write(to: f)
    print(String(format: "%@ : %.0f ms, sortie %dx%d, valeurs %.3f à %.3f", f.lastPathComponent, ms, w, h, mn, mx))
}
