# ML-KEM Test and Metrics Suite

Standalone verification and benchmarking suite for the current `ml-kem/`
implementation. It lives in `ml-kem/tests/` and does not modify the provided
`ml-kem/test.c`.

## What it tests

- NIST ML-KEM-768 known-answer vectors for keypair generation,
  encapsulation, and decapsulation (using `../testvectors.inc`).
- Deterministic KEM functional round trips with freshly generated coins.
- `ntt_asm` against the C `ntt` reference across random and worst-case
  patterns (zero, `+/-q`, alternating `+/-q`, centered values, etc.).
- The wired `poly_ntt` wrapper (`ntt_asm` + `poly_reduce`) against the C
  `ntt` + `poly_reduce` pipeline.
- `invntt_asm` against the C `invntt` reference across random and edge
  patterns (`+/-1664`, alternating, zero, small values, etc.).

All coefficient comparisons are done modulo `q` (or exactly where the wrapper
is expected to match the C pipeline). The run ends with either
`*** ALL TESTS PASSED ***` or `*** TESTS FAILED ***`.

## Building and running

From `ml-kem/tests/`:

```bash
# Correctness in QEMU (cycle numbers are emitted but not meaningful)
make run-qemu PLATFORM=qemu

# Build for the STM32F407 and flash the suite
make flash-stm32 PLATFORM=stm32

# Build only (without flashing)
make PLATFORM=stm32

# Clean local build artifacts only
make clean
```

On hardware, connect to the STM32 UART at 115200 baud as described in the
repository README and capture the serial output. The suite prints a
`METRIC,...` CSV line for every benchmark and a final
`CORRECTNESS,PASS|FAIL` line.

`REPEATS` controls the number of timing repetitions (default: 5 on STM32,
1 on QEMU):

```bash
make flash-stm32 PLATFORM=stm32 REPEATS=5
make run-qemu PLATFORM=qemu EXTRA_CFLAGS=-Werror
```

## Reportable metrics

The suite emits these report-ready metrics:

- Raw kernel cycles: C vs assembly NTT (`ntt_c`, `ntt_asm`), C vs assembly
  invNTT (`invntt_c`, `invntt_asm`), and the current `poly_ntt` wrapper vs
  its C reference pipeline.
- Baseline C cycles for the remaining polynomial operations
  (`basemul_c`, `basemul_acc_c`, `poly_reduce_c`, `poly_tomont_c`,
  `poly_add_c`, `poly_sub_c`) so future assembly replacements can be
  compared against the same suite.
- End-to-end KEM cycles (`keygen`, `encaps`, `decaps`).
- A `sha3_256_32B` cycles metric for tracking the Keccak contribution.
- Assembly code sizes with `make symbols PLATFORM=...`, including the
  `ntt_asm` code size (twiddle table `zetas_asm` is listed separately as
  data and excluded from the NTT code-size limit).

Each `METRIC` line has the format:

```text
METRIC,<name>,<repeats>,<median_cycles>,<min_cycles>,<max_cycles>
```

To turn a board log into a Markdown report snippet (tables + speedups +
assembly symbol sizes):

```bash
python3 report_metrics.py --platform stm32 board.log > metrics.md

# Or through make:
make report PLATFORM=stm32 LOG=board.log > metrics.md
```

QEMU logs are supported for checking the plumbing, but `report_metrics.py`
adds a warning because QEMU cycle counts are not valid performance numbers.
Use STM32F407 output for the final report.
