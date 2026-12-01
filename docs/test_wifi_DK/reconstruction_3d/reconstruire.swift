// Reconstruction 3D à partir d'un dossier de photos, avec Object Capture (macOS, Apple).
// Compiler : swiftc -O reconstruire.swift -o reconstruire
// Lancer   : ./reconstruire <dossier de photos> <sortie.usdz> [preview|reduced|medium]
import Foundation
import RealityKit

setvbuf(stdout, nil, _IOLBF, 0)
let a = CommandLine.arguments
guard a.count >= 3 else {
    print("usage : reconstruire <dossier de photos> <sortie.usdz> [preview|reduced|medium]"); exit(2)
}
guard PhotogrammetrySession.isSupported else { print("Object Capture n'est pas pris en charge ici"); exit(1) }
let entree = URL(fileURLWithPath: a[1], isDirectory: true), sortie = URL(fileURLWithPath: a[2])
let niveaux: [String: PhotogrammetrySession.Request.Detail] = ["preview": .preview, "reduced": .reduced, "medium": .medium]
guard let detail = niveaux[a.count > 3 ? a[3] : "preview"] else { print("niveau inconnu : \(a[3])"); exit(2) }

var config = PhotogrammetrySession.Configuration()
config.featureSensitivity = .high        // images 800x600 de la caméra du DK, peu de détails
config.sampleOrdering = .unordered
config.isObjectMaskingEnabled = false    // garder le décor aide à aligner les vues

Task {
    do {
        let s = try PhotogrammetrySession(input: entree, configuration: config)
        try s.process(requests: [.modelFile(url: sortie, detail: detail)])
        var dernier = -1
        for try await o in s.outputs {
            switch o {
            case .inputComplete: print("photos lues, calcul en cours")
            case .requestProgress(_, let f):
                let p = Int(f * 100)
                if p / 5 != dernier / 5 { dernier = p; print("  \(p) %") }
            case .requestComplete(_, .modelFile(let u)): print("modèle écrit : \(u.path)")
            case .requestError(_, let e): print("échec : \(e)"); exit(1)
            case .invalidSample(let n, let r): print("photo \(n) refusée : \(r)")
            case .skippedSample(let n): print("photo \(n) non placée")
            case .processingComplete: exit(0)
            default: break
            }
        }
    } catch { print("échec : \(error)"); exit(1) }
}
RunLoop.main.run()
