// Profondeur à partir d'UNE photo (estimation monoculaire), avec Depth Anything V2 Small en Core ML.
// Modèle : huggingface.co/apple/coreml-depth-anything-v2-small (Apache 2.0, 49,8 Mo, non versionné ici).
// Compiler : swiftc -O profondeur_photo.swift -o profondeur_photo
// Lancer   : ./profondeur_photo <modele.mlpackage> <dossier de sortie> photo1.png [photo2.png ...]
// Sorties : photo à gauche, profondeur RELATIVE au milieu (rouge = proche, bleu = loin), et la même
// réduite à 54x42 à droite (moyenne par bloc, taille de la matrice du lidar) ; plus un CSV 54x42
// (42 lignes, 1 = proche, 0 = loin, sans échelle : ce ne sont PAS des millimètres).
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

let LW = 54, LH = 42        // matrice du lidar

/// Moyenne pondérée par la surface couverte (les blocs font 9,6 x 9,3 valeurs, pas un entier)
func reduire(_ v: [Float], _ w: Int, _ h: Int) -> [Float] {
    var s = [Float](repeating: 0, count: LW * LH)
    for j in 0..<LH { for i in 0..<LW {
        let x0 = Double(i * w) / Double(LW), x1 = Double((i + 1) * w) / Double(LW)
        let y0 = Double(j * h) / Double(LH), y1 = Double((j + 1) * h) / Double(LH)
        var somme = 0.0, poids = 0.0
        for y in Int(y0)..<min(h, Int(y1.rounded(.up))) { for x in Int(x0)..<min(w, Int(x1.rounded(.up))) {
            let p = (min(x1, Double(x + 1)) - max(x0, Double(x))) * (min(y1, Double(y + 1)) - max(y0, Double(y)))
            somme += p * Double(v[y * w + x]); poids += p
        } }
        s[j * LW + i] = Float(somme / poids)
    } }
    return s
}

func image(_ v: [Float], _ w: Int, _ h: Int, _ mn: Float, _ mx: Float) -> NSBitmapImageRep {
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: w, pixelsHigh: h, bitsPerSample: 8, samplesPerPixel: 3,
                               hasAlpha: false, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: w * 3, bitsPerPixel: 24)!
    for i in 0..<(w * h) { let c = couleur((v[i] - mn) / max(mx - mn, 1e-6))
        rep.bitmapData![i * 3] = c.0; rep.bitmapData![i * 3 + 1] = c.1; rep.bitmapData![i * 3 + 2] = c.2 }
    return rep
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
    let rep = image(v, w, h, mn, mx), petit = reduire(v, w, h), rep2 = image(petit, LW, LH, mn, mx)
    let out = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 2416, pixelsHigh: 600, bitsPerSample: 8, samplesPerPixel: 4,
                               hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: out)
    im.draw(in: NSRect(x: 0, y: 0, width: 800, height: 600)); rep.draw(in: NSRect(x: 808, y: 0, width: 800, height: 600))
    NSGraphicsContext.current?.imageInterpolation = .none        // montrer les cases
    rep2.draw(in: NSRect(x: 1616, y: 0, width: 800, height: 600))
    NSGraphicsContext.current?.flushGraphics()
    let f = sortie.appendingPathComponent(URL(fileURLWithPath: chemin).deletingPathExtension().lastPathComponent + "_profondeur.png")
    try out.representation(using: .png, properties: [:])!.write(to: f)
    let csv = (0..<LH).map { j in (0..<LW).map { String(format: "%.4f", petit[j * LW + $0]) }.joined(separator: ",") }.joined(separator: "\n") + "\n"
    try csv.write(to: sortie.appendingPathComponent(URL(fileURLWithPath: chemin).deletingPathExtension().lastPathComponent + "_54x42.csv"), atomically: true, encoding: .utf8)
    // Matrice complète, pour nuage.py : largeur et hauteur (UInt32) puis Float32
    var brut = Data(); for n in [UInt32(w), UInt32(h)] { withUnsafeBytes(of: n.littleEndian) { brut.append(contentsOf: $0) } }
    v.withUnsafeBufferPointer { brut.append(Data(buffer: $0)) }
    try brut.write(to: sortie.appendingPathComponent(URL(fileURLWithPath: chemin).deletingPathExtension().lastPathComponent + "_profondeur.bin"))
    print(String(format: "%@ : %.0f ms, sortie %dx%d, valeurs %.3f à %.3f", f.lastPathComponent, ms, w, h, mn, mx))
}
