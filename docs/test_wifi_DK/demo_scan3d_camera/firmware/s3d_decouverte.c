/* s3d_decouverte : découverte du PC avec code secret (voir s3d_decouverte.h). */
#include <string.h>
#include "s3d_decouverte.h"

/* ------------------------------- SHA-256 ------------------------------------ */
typedef struct
{
  uint32_t h[8];
  uint8_t bloc[64];
  uint32_t n;          /* octets dans bloc */
  uint64_t total;      /* octets traités */
} Sha256_t;

static const uint32_t K[64] =
{
  0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
  0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
  0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
  0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
  0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
  0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
  0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
  0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

#define ROTR(x, n)  (((x) >> (n)) | ((x) << (32U - (n))))

static void sha_bloc(Sha256_t *c, const uint8_t *p)
{
  uint32_t w[64], a, b, cc, d, e, f, g, h;
  for (uint32_t i = 0; i < 16U; i++)
  {
    w[i] = ((uint32_t)p[4U * i] << 24) | ((uint32_t)p[4U * i + 1U] << 16) |
           ((uint32_t)p[4U * i + 2U] << 8) | (uint32_t)p[4U * i + 3U];
  }
  for (uint32_t i = 16; i < 64U; i++)
  {
    uint32_t s0 = ROTR(w[i - 15U], 7U) ^ ROTR(w[i - 15U], 18U) ^ (w[i - 15U] >> 3);
    uint32_t s1 = ROTR(w[i - 2U], 17U) ^ ROTR(w[i - 2U], 19U) ^ (w[i - 2U] >> 10);
    w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
  }
  a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3];
  e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
  for (uint32_t i = 0; i < 64U; i++)
  {
    uint32_t S1 = ROTR(e, 6U) ^ ROTR(e, 11U) ^ ROTR(e, 25U);
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t t1 = h + S1 + ch + K[i] + w[i];
    uint32_t S0 = ROTR(a, 2U) ^ ROTR(a, 13U) ^ ROTR(a, 22U);
    uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
    uint32_t t2 = S0 + maj;
    h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
  }
  c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
  c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha_init(Sha256_t *c)
{
  static const uint32_t h0[8] =
  {
    0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU, 0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U
  };
  memcpy(c->h, h0, sizeof(h0));
  c->n = 0U;
  c->total = 0U;
}

static void sha_maj(Sha256_t *c, const uint8_t *p, size_t len)
{
  c->total += len;
  while (len > 0U)
  {
    uint32_t k = 64U - c->n;
    if (k > len) k = (uint32_t)len;
    memcpy(&c->bloc[c->n], p, k);
    c->n += k; p += k; len -= k;
    if (c->n == 64U)
    {
      sha_bloc(c, c->bloc);
      c->n = 0U;
    }
  }
}

static void sha_fin(Sha256_t *c, uint8_t out[32])
{
  uint64_t bits = c->total * 8U;
  uint8_t pad = 0x80U, zero = 0U, lg[8];
  sha_maj(c, &pad, 1U);
  while (c->n != 56U) sha_maj(c, &zero, 1U);
  for (uint32_t i = 0; i < 8U; i++) lg[i] = (uint8_t)(bits >> (56U - 8U * i));
  sha_maj(c, lg, 8U);
  for (uint32_t i = 0; i < 8U; i++)
  {
    out[4U * i] = (uint8_t)(c->h[i] >> 24); out[4U * i + 1U] = (uint8_t)(c->h[i] >> 16);
    out[4U * i + 2U] = (uint8_t)(c->h[i] >> 8); out[4U * i + 3U] = (uint8_t)c->h[i];
  }
}

void S3d_Sha256(const uint8_t *data, size_t len, uint8_t out[32])
{
  Sha256_t c;
  sha_init(&c);
  sha_maj(&c, data, len);
  sha_fin(&c, out);
}

void S3d_HmacSha256(const uint8_t *cle, size_t cle_len, const uint8_t *data, size_t len, uint8_t out[32])
{
  uint8_t k[64] = {0}, pad[64], interne[32];
  Sha256_t c;

  if (cle_len > 64U) { S3d_Sha256(cle, cle_len, k); } else { memcpy(k, cle, cle_len); }

  for (uint32_t i = 0; i < 64U; i++) pad[i] = k[i] ^ 0x36U;
  sha_init(&c); sha_maj(&c, pad, 64U); sha_maj(&c, data, len); sha_fin(&c, interne);

  for (uint32_t i = 0; i < 64U; i++) pad[i] = k[i] ^ 0x5cU;
  sha_init(&c); sha_maj(&c, pad, 64U); sha_maj(&c, interne, 32U); sha_fin(&c, out);
}

/* ------------------------------ Messages ------------------------------------ */
void S3d_NouveauNonce(uint8_t nonce[S3D_NONCE_TAILLE], uint32_t entropie1, uint32_t entropie2)
{
  static uint8_t etat[32];
  static uint32_t compteur;
  uint8_t entree[32 + 12], h[32];

  compteur++;
  memcpy(entree, etat, 32U);
  memcpy(&entree[32], &compteur, 4U);
  memcpy(&entree[36], &entropie1, 4U);
  memcpy(&entree[40], &entropie2, 4U);
  S3d_Sha256(entree, sizeof(entree), h);
  memcpy(etat, h, 32U);
  memcpy(nonce, h, S3D_NONCE_TAILLE);
}

size_t S3d_Question(uint8_t *buf, const uint8_t nonce[S3D_NONCE_TAILLE])
{
  memcpy(buf, "S3DQ", 4U);
  memcpy(&buf[4], nonce, S3D_NONCE_TAILLE);
  return S3D_QUESTION_TAILLE;
}

void S3d_Preuve(const char *secret, const uint8_t nonce[S3D_NONCE_TAILLE], uint16_t port_tcp,
                uint8_t preuve[S3D_PREUVE_TAILLE])
{
  uint8_t data[4 + S3D_NONCE_TAILLE + 2], mac[32];
  memcpy(data, "S3DA", 4U);
  memcpy(&data[4], nonce, S3D_NONCE_TAILLE);
  data[4 + S3D_NONCE_TAILLE] = (uint8_t)port_tcp;            /* petit-boutiste */
  data[5 + S3D_NONCE_TAILLE] = (uint8_t)(port_tcp >> 8);
  S3d_HmacSha256((const uint8_t *)secret, strlen(secret), data, sizeof(data), mac);
  memcpy(preuve, mac, S3D_PREUVE_TAILLE);
}

S3dMessage_t S3d_Analyser(const uint8_t *msg, size_t len, const char *secret,
                          const uint8_t nonce[S3D_NONCE_TAILLE], uint16_t *port_tcp)
{
  if ((len == S3D_BALISE_TAILLE) && (memcmp(msg, "S3DB", 4U) == 0))
  {
    return S3D_MSG_BALISE;
  }
  if ((len == S3D_REPONSE_TAILLE) && (memcmp(msg, "S3DA", 4U) == 0))
  {
    uint8_t attendu[S3D_PREUVE_TAILLE], diff = 0U;
    uint16_t port = (uint16_t)(msg[4] | ((uint16_t)msg[5] << 8));
    S3d_Preuve(secret, nonce, port, attendu);
    for (uint32_t i = 0; i < S3D_PREUVE_TAILLE; i++) diff |= (uint8_t)(attendu[i] ^ msg[6U + i]);  /* temps constant */
    if ((diff != 0U) || (port == 0U))
    {
      return S3D_MSG_REPONSE_REFUSEE;
    }
    *port_tcp = port;
    return S3D_MSG_REPONSE_OK;
  }
  return S3D_MSG_INCONNU;
}
