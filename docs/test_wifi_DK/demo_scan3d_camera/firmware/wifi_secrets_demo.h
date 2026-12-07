/* Valeurs de DÉMONSTRATION, publiques (versionnées) : utilisées par le firmware prêt à
 * flasher (../firmware_pret/) et, par défaut, par pc/recepteur_scan3d.py.
 * Ne servent qu'à ce kit : ne les réutiliser nulle part ailleurs.
 * Pour des valeurs privées : copier wifi_secrets_template.h en wifi_secrets.h (ignoré par git). */
#ifndef WIFI_SECRETS_H
#define WIFI_SECRETS_H

#define SCAN3D_AP_SSID        "Scan3D-DK"
#define SCAN3D_AP_PASSWORD    "scan3d-demo-zseik6"   /* mot de passe du Wi-Fi Scan3D-DK */
#define SCAN3D_SECRET         "scan3d-code-yigkap"   /* code partagé kit <-> récepteur */

#endif /* WIFI_SECRETS_H */
