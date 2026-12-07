# 3Dscan2A : scanner 3D sur STM32N6570-DK

> ## ▶ Flasher un kit et voir la démo : **[GUIDE_FLASHER.md](GUIDE_FLASHER.md)**
> Aucune compilation. Mac et Windows. Le kit crée le Wi-Fi **Scan3D-DK** et envoie ses trames à l'ordinateur.

## Contenu

| Dossier | Contenu |
|---|---|
| [`GUIDE_FLASHER.md`](GUIDE_FLASHER.md) | Flasher le firmware prêt à l'emploi, puis utiliser le kit |
| [`kit_wifi/`](kit_wifi) | Démo Wi-Fi du kit (carte X-NUCLEO-67W61M1) |
| `kit_wifi/firmware_pret/` | Le fichier à flasher (`scan3d_kit-trusted.bin`) |
| `kit_wifi/pc/` | Récepteur et interface web : `Scan3D.command` (Mac), `Scan3D_Windows.py` (Windows) |
| `kit_wifi/firmware/` | Sources C du firmware (Wi-Fi, découverte du PC, écran, caméra) |
| `kit_wifi/outils/` | Scripts pour recompiler depuis le pack ST, voir [`kit_wifi/DEVELOPPER.md`](kit_wifi/DEVELOPPER.md) |
| [`rapports/`](rapports) | Comptes rendus de séance (PDF et source Typst) |
| [`reconstruction_3d/`](reconstruction_3d) | Modèle 3D à partir des photos du kit (Mac, voir ci-dessous) |
| `references/` | Documentation : capteur VL53L9CX, module Wi-Fi, remarques |
| `carte_fille_A/` | Carte fille A (KiCad) |

## Reconstruction 3D sur le Mac

- `reconstruire.swift` : modèle 3D (Object Capture) à partir d'un dossier de photos. Exemple : `casque/`,
  30 photos de la caméra du kit (01/12/2026). Pas d'échelle en mm.
- `profondeur_photo.swift` : profondeur relative d'une seule photo (Depth Anything V2 Small, Core ML,
  modèle à télécharger sur huggingface.co/apple/coreml-depth-anything-v2-small), réduite aussi en 54×42.
- `nuage.py` : nuage de points coloré (`.ply` et page `.html`) à partir de la photo et de sa profondeur.

```bash
swiftc -O reconstruction_3d/reconstruire.swift -o reconstruire
./reconstruire <dossier de photos> <sortie.usdz> reduced
```
