/**
  * s3d_decouverte : découverte du PC récepteur sur le réseau Wi-Fi, avec code secret.
  *
  * Le DK ne connaît plus l'IP du PC à la compilation. Il la découvre en UDP (port 5003) :
  *
  *   PC -> DK          "S3DB" | uint16 port_tcp                (balise du PC, toutes les 2 s)
  *   DK -> PC          "S3DQ" | nonce[16]                      (question, en réponse à une balise)
  *   PC -> DK          "S3DA" | uint16 port_tcp | preuve[16]   (réponse)
  *
  *   preuve = HMAC-SHA256(code secret, "S3DA" | nonce | port_tcp)[0..15]
  *
  * Le DK ne se connecte qu'à un PC qui connaît le code secret (SCAN3D_SECRET dans
  * wifi_secrets.h, passé au récepteur Python par --secret). Le nonce change à chaque
  * essai : rejouer une ancienne réponse ne marche pas. La balise ne prouve rien : elle
  * sert seulement à faire connaître l'adresse du PC. Le PC l'envoie en diffusion et, sur un
  * petit sous-réseau privé (/24 ou moins), en direct à chaque adresse, car la diffusion
  * n'a pas donné de réponse du DK à l'essai. Le DK ne diffuse rien : avec le pilote
  * W6X 1.3.0, une socket UDP liée n'émet que vers un pair qui lui a déjà écrit.
  * Limite : les trames lidar restent en clair sur le réseau (pas de chiffrement).
  *
  * Ce module ne dépend ni du pilote Wi-Fi ni de la HAL : il est testé sur PC
  * (voir pc/test_decouverte.sh).
  */
#ifndef S3D_DECOUVERTE_H
#define S3D_DECOUVERTE_H

#include <stdint.h>
#include <stddef.h>

#define S3D_DECOUVERTE_PORT   5003U
#define S3D_NONCE_TAILLE      16U
#define S3D_PREUVE_TAILLE     16U
#define S3D_QUESTION_TAILLE   (4U + S3D_NONCE_TAILLE)            /* 20 octets */
#define S3D_BALISE_TAILLE     (4U + 2U)                           /* 6 octets */
#define S3D_REPONSE_TAILLE    (4U + 2U + S3D_PREUVE_TAILLE)       /* 22 octets */

typedef enum
{
  S3D_MSG_INCONNU = 0,     /* autre chose (ou notre propre question renvoyée) */
  S3D_MSG_BALISE,          /* balise d'un PC : lui reposer la question en direct */
  S3D_MSG_REPONSE_OK,      /* réponse avec la bonne preuve : port_tcp rempli */
  S3D_MSG_REPONSE_REFUSEE  /* réponse avec une mauvaise preuve (mauvais code secret) */
} S3dMessage_t;

/* SHA-256 et HMAC-SHA256 (FIPS 180-4, RFC 2104), sans allocation. */
void S3d_Sha256(const uint8_t *data, size_t len, uint8_t out[32]);
void S3d_HmacSha256(const uint8_t *cle, size_t cle_len, const uint8_t *data, size_t len, uint8_t out[32]);

/* Fabrique un nonce à partir d'un compteur interne et de l'entropie fournie
 * (temps, compteur matériel...). */
void S3d_NouveauNonce(uint8_t nonce[S3D_NONCE_TAILLE], uint32_t entropie1, uint32_t entropie2);

/* Écrit la question dans buf (S3D_QUESTION_TAILLE octets), retourne sa taille. */
size_t S3d_Question(uint8_t *buf, const uint8_t nonce[S3D_NONCE_TAILLE]);

/* Calcule la preuve attendue (utilisée par S3d_Analyser, et par les tests). */
void S3d_Preuve(const char *secret, const uint8_t nonce[S3D_NONCE_TAILLE], uint16_t port_tcp,
                uint8_t preuve[S3D_PREUVE_TAILLE]);

/* Analyse un message UDP reçu pendant la découverte. */
S3dMessage_t S3d_Analyser(const uint8_t *msg, size_t len, const char *secret,
                          const uint8_t nonce[S3D_NONCE_TAILLE], uint16_t *port_tcp);

#endif /* S3D_DECOUVERTE_H */
