/* Modèle : copier en wifi_secrets.h (ignoré par git) et remplir.
 * Ne jamais committer wifi_secrets.h. */
#ifndef WIFI_SECRETS_H
#define WIFI_SECRETS_H

/* La carte crée son propre réseau Wi-Fi (point d'accès, WPA2, canal 6) ; le PC s'y
 * connecte avec ce mot de passe. Pas besoin de box ni de partage de connexion. */
#define SCAN3D_AP_SSID        "Scan3D-DK"
#define SCAN3D_AP_PASSWORD    "MotDePasse"      /* au moins 8 caractères */

/* Découverte du PC (par défaut) : le DK cherche le PC sur le réseau et ne se connecte
 * qu'à celui qui connaît ce code. Le même code est donné au récepteur :
 *     python3 pc/recepteur_scan3d.py --secret "<le même code>"
 * Au moins 8 caractères ; choisir un code propre à l'équipe, pas le mot de passe Wi-Fi. */
#define SCAN3D_SECRET         "ChangerCeCode2026"

/* Option : IP fixe du PC (la découverte est alors désactivée).
 * Décommenter seulement si la découverte ne marche pas. */
/* #define SCAN3D_PC_IP       "192.168.1.10" */
/* #define SCAN3D_PC_PORT     5002 */

#endif /* WIFI_SECRETS_H */
