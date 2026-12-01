/* Test sur PC (Linux/macOS) du module firmware/s3d_decouverte.c contre recepteur_scan3d.py.
 * Voir test_decouverte.sh. Joue le rôle du DK : question en direct à 127.0.0.1:5003. */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include "s3d_decouverte.h"

static void hex(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) printf("%02x", p[i]); printf("\n"); }

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "sha") == 0)          /* sha <texte> | hmac <cle> <texte> */
  {
    uint8_t h[32]; S3d_Sha256((const uint8_t *)argv[2], strlen(argv[2]), h); hex(h, 32); return 0;
  }
  if (argc > 1 && strcmp(argv[1], "hmac") == 0)
  {
    uint8_t h[32]; S3d_HmacSha256((const uint8_t *)argv[2], strlen(argv[2]), (const uint8_t *)argv[3], strlen(argv[3]), h);
    hex(h, 32); return 0;
  }
  const char *secret = argv[2];                         /* dk <secret> */
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  struct timeval tv = { 1, 0 };
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  struct sockaddr_in pc = {0};
  pc.sin_family = AF_INET; pc.sin_port = htons(S3D_DECOUVERTE_PORT); pc.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  uint8_t nonce[S3D_NONCE_TAILLE], q[S3D_QUESTION_TAILLE], r[64];
  S3d_NouveauNonce(nonce, 1234U, (uint32_t)getpid());
  for (int essai = 0; essai < 5; essai++)
  {
    sendto(s, q, S3d_Question(q, nonce), 0, (struct sockaddr *)&pc, sizeof(pc));
    ssize_t n = recv(s, r, sizeof(r), 0);
    if (n <= 0) continue;
    uint16_t port = 0;
    S3dMessage_t m = S3d_Analyser(r, (size_t)n, secret, nonce, &port);
    if (m == S3D_MSG_REPONSE_OK) { printf("OK port %u\n", port); return 0; }
    if (m == S3D_MSG_REPONSE_REFUSEE) { printf("REFUSE\n"); return 2; }
  }
  printf("PAS DE REPONSE\n");
  return 1;
}
