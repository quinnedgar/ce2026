/*
 * ML-KEM standalone verification and metrics suite.
 *
 * Built and run from ml-kem/tests/ without modifying ml-kem/test.c.
 * Verifies:
 *   - NIST KEM known-answer vectors (keypair, encaps, decaps)
 *   - deterministic KEM functional round trips
 *   - ntt_asm and invntt_asm against the C reference kernels
 *   - poly_ntt wrapper against the C ntt + poly_reduce pipeline
 * Produces:
 *   - report-friendly correctness results
 *   - METRIC CSV lines with median/min/max cycle counts on STM32F407
 *     (QEMU numbers are emitted for plumbing checks but are not meaningful)
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "api.h"
#include "asm.h"
#include "fips202.h"
#include "hal.h"
#include "ntt.h"
#include "params.h"
#include "poly.h"
#include "polyvec.h"
#include "reduce.h"

#include "../testvectors.inc"

#ifndef BENCH_REPEATS
#ifdef MPS2_AN386
#define BENCH_REPEATS 1
#else
#define BENCH_REPEATS 5
#endif
#endif

#define MAX_BENCH_REPEATS 15

static int failures;

/* Scratch buffers for correctness tests. */
static poly test_in;
static poly test_ref;
static poly test_got;

/* Buffers for kernel benchmarks. */
static poly bench_a;
static poly bench_b;
static poly bench_r;
static polyvec bench_va;
static polyvec bench_vb;
static uint8_t bench_msg[32] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
    0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f
};
static uint8_t bench_hash[32];

/* Buffers for KEM benchmarks. */
static uint8_t bench_pk[pqcrystals_kyber768_ref_PUBLICKEYBYTES];
static uint8_t bench_sk[pqcrystals_kyber768_ref_SECRETKEYBYTES];
static uint8_t bench_ct[pqcrystals_kyber768_ref_CIPHERTEXTBYTES];
static uint8_t bench_ss[pqcrystals_kyber768_ref_BYTES];

static volatile uint32_t bench_sink;

static uint32_t rng_state = 0x9e3779b9u;

static uint32_t rng32(void)
{
  uint32_t x = rng_state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rng_state = x;
  return x;
}

static void fill_random_bytes(uint8_t *out, size_t len)
{
  size_t i;
  uint32_t word = 0;

  for (i = 0; i < len; i++) {
    if ((i & 3u) == 0u) {
      word = rng32();
    }
    out[i] = (uint8_t)(word >> (8u * (i & 3u)));
  }
}

static int mod_q(int16_t x)
{
  int32_t v = (int32_t)x % KYBER_Q;
  if (v < 0) {
    v += KYBER_Q;
  }
  return (int)v;
}

static int bytes_match(const char *label,
                       const uint8_t *got,
                       const uint8_t *expected,
                       size_t len)
{
  size_t i;
  char line[192];

  for (i = 0; i < len; i++) {
    if (got[i] != expected[i]) {
      snprintf(line, sizeof(line),
               "[FAIL] %s: byte %u got 0x%02X expected 0x%02X",
               label, (unsigned int)i, (unsigned int)got[i],
               (unsigned int)expected[i]);
      hal_send_str(line);
      failures++;
      return 0;
    }
  }
  return 1;
}

static int poly_match_mod_q(const char *label,
                            const poly *got,
                            const poly *expected)
{
  unsigned int i;
  char line[192];

  for (i = 0; i < KYBER_N; i++) {
    int g = mod_q(got->coeffs[i]);
    int e = mod_q(expected->coeffs[i]);
    if (g != e) {
      snprintf(line, sizeof(line),
               "[FAIL] %s: index %u got %d (mod %d) expected %d (mod %d)",
               label, i, (int)got->coeffs[i], g,
               (int)expected->coeffs[i], e);
      hal_send_str(line);
      failures++;
      return 0;
    }
  }
  return 1;
}

static int poly_match_exact(const char *label,
                            const poly *got,
                            const poly *expected)
{
  unsigned int i;
  char line[192];

  for (i = 0; i < KYBER_N; i++) {
    if (got->coeffs[i] != expected->coeffs[i]) {
      snprintf(line, sizeof(line),
               "[FAIL] %s: index %u got %d expected %d",
               label, i, (int)got->coeffs[i],
               (int)expected->coeffs[i]);
      hal_send_str(line);
      failures++;
      return 0;
    }
  }
  return 1;
}

static void fill_ntt_input(poly *p, int pattern)
{
  unsigned int i;

  switch (pattern) {
    case 0:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (int16_t)((int32_t)(rng32() % KYBER_Q) -
                                 KYBER_Q / 2);
      }
      break;
    case 1:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (int16_t)((int32_t)(rng32() % (2 * KYBER_Q - 1)) -
                                 (KYBER_Q - 1));
      }
      break;
    case 2:
      memset(p->coeffs, 0, sizeof(p->coeffs));
      break;
    case 3:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = KYBER_Q;
      }
      break;
    case 4:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = -KYBER_Q;
      }
      break;
    case 5:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (i & 1u) ? (int16_t)-KYBER_Q : (int16_t)KYBER_Q;
      }
      break;
    case 6:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (int16_t)(KYBER_Q / 2);
      }
      break;
    default:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (i & 1u) ? (int16_t)-(KYBER_Q / 2)
                                : (int16_t)(KYBER_Q / 2);
      }
      break;
  }
}

static void fill_invntt_input(poly *p, int pattern)
{
  unsigned int i;

  switch (pattern) {
    case 0:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (int16_t)((int32_t)(rng32() % KYBER_Q) -
                                 KYBER_Q / 2);
      }
      break;
    case 1:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (int16_t)((int32_t)(rng32() % (2 * KYBER_Q - 1)) -
                                 (KYBER_Q - 1));
      }
      break;
    case 2:
      memset(p->coeffs, 0, sizeof(p->coeffs));
      break;
    case 3:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = 1664;
      }
      break;
    case 4:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = -1664;
      }
      break;
    case 5:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (i & 1u) ? (int16_t)-1664 : (int16_t)1664;
      }
      break;
    case 6:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (i & 1u) ? (int16_t)-1 : (int16_t)1;
      }
      break;
    default:
      for (i = 0; i < KYBER_N; i++) {
        p->coeffs[i] = (int16_t)((int32_t)(rng32() % 17) - 8);
      }
      break;
  }
}

static void test_kem_vectors(void)
{
  static uint8_t pk[pqcrystals_kyber768_ref_PUBLICKEYBYTES];
  static uint8_t sk[pqcrystals_kyber768_ref_SECRETKEYBYTES];
  static uint8_t ct[pqcrystals_kyber768_ref_CIPHERTEXTBYTES];
  static uint8_t ss[pqcrystals_kyber768_ref_BYTES];
  int before = failures;

  pqcrystals_kyber768_ref_keypair_derand(pk, sk, tv_keypair_coins);
  (void)bytes_match("keypair public key", pk, tv_expected_pk, sizeof(pk));
  (void)bytes_match("keypair secret key", sk, tv_expected_sk, sizeof(sk));

  pqcrystals_kyber768_ref_enc_derand(ct, ss, tv_encaps_pk, tv_encaps_coins);
  (void)bytes_match("encapsulation ciphertext", ct, tv_expected_ct,
                    sizeof(ct));
  (void)bytes_match("encapsulation shared secret", ss,
                    tv_expected_ss_encaps, sizeof(ss));

  pqcrystals_kyber768_ref_dec(ss, tv_decaps_ct, tv_decaps_sk);
  (void)bytes_match("decapsulation shared secret", ss,
                    tv_expected_ss_decaps, sizeof(ss));

  if (failures == before) {
    hal_send_str("[PASS] KEM known-answer vectors");
  } else {
    hal_send_str("[FAIL] KEM known-answer vectors");
  }
}

static void test_kem_functional(void)
{
  static uint8_t pk[pqcrystals_kyber768_ref_PUBLICKEYBYTES];
  static uint8_t sk[pqcrystals_kyber768_ref_SECRETKEYBYTES];
  static uint8_t ct[pqcrystals_kyber768_ref_CIPHERTEXTBYTES];
  static uint8_t coins_keypair[pqcrystals_kyber768_ref_KEYPAIRCOINBYTES];
  static uint8_t coins_enc[pqcrystals_kyber768_ref_ENCCOINBYTES];
  static uint8_t ss_enc[pqcrystals_kyber768_ref_BYTES];
  static uint8_t ss_dec[pqcrystals_kyber768_ref_BYTES];
  unsigned int iter;
  int before = failures;

  for (iter = 0; iter < 2; iter++) {
    fill_random_bytes(coins_keypair, sizeof(coins_keypair));
    fill_random_bytes(coins_enc, sizeof(coins_enc));

    pqcrystals_kyber768_ref_keypair_derand(pk, sk, coins_keypair);
    pqcrystals_kyber768_ref_enc_derand(ct, ss_enc, pk, coins_enc);
    pqcrystals_kyber768_ref_dec(ss_dec, ct, sk);

    (void)bytes_match("functional KEM shared secret", ss_enc, ss_dec,
                      sizeof(ss_dec));
  }

  if (failures == before) {
    hal_send_str("[PASS] deterministic KEM functional round trips");
  } else {
    hal_send_str("[FAIL] deterministic KEM functional round trips");
  }
}

static void test_ntt_asm(void)
{
  unsigned int pattern;
  char label[64];
  int before = failures;

  for (pattern = 0; pattern < 8; pattern++) {
    fill_ntt_input(&test_in, (int)pattern);

    test_ref = test_in;
    ntt(test_ref.coeffs);
    test_got = test_in;
    ntt_asm(test_got.coeffs);
    snprintf(label, sizeof(label), "ntt_asm pattern %u", pattern);
    (void)poly_match_mod_q(label, &test_got, &test_ref);

    test_ref = test_in;
    ntt(test_ref.coeffs);
    poly_reduce(&test_ref);
    test_got = test_in;
    poly_ntt(&test_got);
    snprintf(label, sizeof(label), "poly_ntt pattern %u", pattern);
    (void)poly_match_exact(label, &test_got, &test_ref);
  }

  if (failures == before) {
    hal_send_str("[PASS] ntt_asm and poly_ntt against C reference");
  } else {
    hal_send_str("[FAIL] ntt_asm and poly_ntt against C reference");
  }
}

static void test_invntt_asm(void)
{
  unsigned int pattern;
  char label[64];
  int before = failures;

  for (pattern = 0; pattern < 8; pattern++) {
    fill_invntt_input(&test_in, (int)pattern);

    test_ref = test_in;
    invntt(test_ref.coeffs);
    test_got = test_in;
    invntt_asm(test_got.coeffs);
    snprintf(label, sizeof(label), "invntt_asm pattern %u", pattern);
    (void)poly_match_mod_q(label, &test_got, &test_ref);
  }

  if (failures == before) {
    hal_send_str("[PASS] invntt_asm against C reference");
  } else {
    hal_send_str("[FAIL] invntt_asm against C reference");
  }
}

static void init_bench_data(void)
{
  unsigned int i;
  unsigned int k;

  for (i = 0; i < KYBER_N; i++) {
    bench_a.coeffs[i] = (int16_t)((int32_t)(rng32() % KYBER_Q) -
                                  KYBER_Q / 2);
    bench_b.coeffs[i] = (int16_t)((int32_t)(rng32() % KYBER_Q) -
                                  KYBER_Q / 2);
    bench_r.coeffs[i] = 0;
  }

  for (k = 0; k < KYBER_K; k++) {
    for (i = 0; i < KYBER_N; i++) {
      bench_va.vec[k].coeffs[i] =
          (int16_t)((int32_t)(rng32() % KYBER_Q) - KYBER_Q / 2);
      bench_vb.vec[k].coeffs[i] =
          (int16_t)((int32_t)(rng32() % KYBER_Q) - KYBER_Q / 2);
    }
  }
}

static void bench_ntt_c(void)
{
  ntt(bench_a.coeffs);
  bench_sink ^= (uint16_t)bench_a.coeffs[0];
}

static void bench_ntt_asm(void)
{
  ntt_asm(bench_a.coeffs);
  bench_sink ^= (uint16_t)bench_a.coeffs[0];
}

static void bench_invntt_c(void)
{
  invntt(bench_a.coeffs);
  bench_sink ^= (uint16_t)bench_a.coeffs[0];
}

static void bench_invntt_asm(void)
{
  invntt_asm(bench_a.coeffs);
  bench_sink ^= (uint16_t)bench_a.coeffs[0];
}

static void bench_poly_ntt_current(void)
{
  poly_ntt(&bench_a);
  bench_sink ^= (uint16_t)bench_a.coeffs[0];
}

static void bench_poly_ntt_c_ref(void)
{
  ntt(bench_a.coeffs);
  poly_reduce(&bench_a);
  bench_sink ^= (uint16_t)bench_a.coeffs[0];
}

static void bench_basemul_c(void)
{
  poly_basemul_montgomery(&bench_r, &bench_a, &bench_b);
  bench_sink ^= (uint16_t)bench_r.coeffs[0];
}

static void bench_basemul_acc_c(void)
{
  polyvec_basemul_acc_montgomery(&bench_r, &bench_va, &bench_vb);
  bench_sink ^= (uint16_t)bench_r.coeffs[0];
}

static void bench_poly_reduce_c(void)
{
  poly_reduce(&bench_a);
  bench_sink ^= (uint16_t)bench_a.coeffs[0];
}

static void bench_poly_tomont_c(void)
{
  poly_tomont(&bench_a);
  bench_sink ^= (uint16_t)bench_a.coeffs[0];
}

static void bench_poly_add_c(void)
{
  poly_add(&bench_r, &bench_a, &bench_b);
  bench_sink ^= (uint16_t)bench_r.coeffs[0];
}

static void bench_poly_sub_c(void)
{
  poly_sub(&bench_r, &bench_a, &bench_b);
  bench_sink ^= (uint16_t)bench_r.coeffs[0];
}

static void bench_sha3_256(void)
{
  sha3_256(bench_hash, bench_msg, sizeof(bench_msg));
  bench_sink ^= (uint16_t)(bench_hash[0] | ((uint16_t)bench_hash[1] << 8));
}

static void bench_kem_keypair(void)
{
  (void)pqcrystals_kyber768_ref_keypair(bench_pk, bench_sk);
  bench_sink ^= (uint16_t)(bench_pk[0] | ((uint16_t)bench_sk[0] << 8));
}

static void bench_kem_encaps(void)
{
  (void)pqcrystals_kyber768_ref_enc(bench_ct, bench_ss, bench_pk);
  bench_sink ^= (uint16_t)(bench_ct[0] | ((uint16_t)bench_ss[0] << 8));
}

static void bench_kem_decaps(void)
{
  (void)pqcrystals_kyber768_ref_dec(bench_ss, bench_ct, bench_sk);
  bench_sink ^= (uint16_t)(bench_ss[0] | ((uint16_t)bench_ss[1] << 8));
}

static void bench_metric(const char *name, void (*fn)(void))
{
  uint64_t samples[MAX_BENCH_REPEATS];
  int n = BENCH_REPEATS;
  int i;
  int j;
  uint64_t median;
  uint64_t min_cycles;
  uint64_t max_cycles;
  char line[192];

  if (n < 1) {
    n = 1;
  }
  if (n > MAX_BENCH_REPEATS) {
    n = MAX_BENCH_REPEATS;
  }

  for (i = 0; i < n; i++) {
    uint64_t start = hal_get_time();
    fn();
    samples[i] = hal_get_time() - start;
  }

  for (i = 0; i < n; i++) {
    for (j = i + 1; j < n; j++) {
      if (samples[j] < samples[i]) {
        uint64_t tmp = samples[i];
        samples[i] = samples[j];
        samples[j] = tmp;
      }
    }
  }

  min_cycles = samples[0];
  max_cycles = samples[n - 1];
  median = samples[n / 2];

  snprintf(line, sizeof(line),
           "METRIC,%s,%d,%llu,%llu,%llu",
           name, n,
           (unsigned long long)median,
           (unsigned long long)min_cycles,
           (unsigned long long)max_cycles);
  hal_send_str(line);
}

static void run_metrics(void)
{
  init_bench_data();

  hal_send_str("=== Metrics ===");
#ifdef MPS2_AN386
  hal_send_str("PLATFORM,QEMU,cycle_counts_not_meaningful");
#else
  hal_send_str("PLATFORM,STM32F407,CLOCK_BENCHMARK_24MHz");
#endif

  bench_metric("ntt_c", bench_ntt_c);
  bench_metric("ntt_asm", bench_ntt_asm);
  bench_metric("invntt_c", bench_invntt_c);
  bench_metric("invntt_asm", bench_invntt_asm);
  bench_metric("poly_ntt_current", bench_poly_ntt_current);
  bench_metric("poly_ntt_c_ref", bench_poly_ntt_c_ref);
  bench_metric("basemul_c", bench_basemul_c);
  bench_metric("basemul_acc_c", bench_basemul_acc_c);
  bench_metric("poly_reduce_c", bench_poly_reduce_c);
  bench_metric("poly_tomont_c", bench_poly_tomont_c);
  bench_metric("poly_add_c", bench_poly_add_c);
  bench_metric("poly_sub_c", bench_poly_sub_c);
  bench_metric("sha3_256_32B", bench_sha3_256);
  bench_metric("keygen", bench_kem_keypair);
  bench_metric("encaps", bench_kem_encaps);
  bench_metric("decaps", bench_kem_decaps);

  bench_sink ^= 0x1u;
}

int main(void)
{
  char line[128];

  hal_setup(CLOCK_BENCHMARK);
  hal_send_str("=== ML-KEM Test Suite ===");

  test_kem_vectors();
  test_kem_functional();
  test_ntt_asm();
  test_invntt_asm();

  run_metrics();

  if (failures == 0) {
    hal_send_str("CORRECTNESS,PASS");
    hal_send_str("*** ALL TESTS PASSED ***");
    return 0;
  }

  snprintf(line, sizeof(line), "CORRECTNESS,FAIL,%d", failures);
  hal_send_str(line);
  hal_send_str("*** TESTS FAILED ***");
  return 1;
}
