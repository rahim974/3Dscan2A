# Reconstruction 3D sur le Mac (Object Capture)

- `reconstruire.swift` : crée un modèle 3D à partir d'un dossier de photos (macOS, Apple silicon).
- `casque/` : premier modèle, obtenu le 01/12/2026 à partir de 30 photos 800x600 de la caméra du
  STM32N6570-DK (29 placées). `casque.usdz` s'ouvre avec Aperçu ; `casque_vues.png` montre six angles.
  Pas d'échelle en mm, relief non mesuré.

```bash
swiftc -O reconstruire.swift -o reconstruire
./reconstruire <dossier de photos> <sortie.usdz> reduced
```

Conseils : objet mat et texturé, fond à motifs, lumière diffuse, 30 à 40 vues sur deux hauteurs.
