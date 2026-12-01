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

## Profondeur à partir d'une seule photo

`profondeur_photo.swift` (Depth Anything V2 Small, Core ML) : photo, profondeur relative 518x392, et la
même réduite à 54x42 (taille du lidar), avec un CSV. Valeurs sans échelle (1 = proche), pas des mm.
Le modèle (49,8 Mo, Apache 2.0) est à télécharger : huggingface.co/apple/coreml-depth-anything-v2-small.

```bash
swiftc -O profondeur_photo.swift -o profondeur_photo
./profondeur_photo DepthAnythingV2SmallF16.mlpackage sortie photo1.png
```

Relief d'un seul côté (nuage de points coloré, page à ouvrir dans un navigateur), sans échelle :

```bash
python3 nuage.py photo1.png sortie/photo1_profondeur.bin relief   # relief.ply et relief.html
```
