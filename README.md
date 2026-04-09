# Out-of-Order RISC-V Processor Simulator

A cycle-accurate simulator of a 32-bit out-of-order RISC-V core in C++, using Tomasulo-style register renaming, per-unit reservation stations and a reorder buffer for precise exceptions.

![C++](https://img.shields.io/badge/C%2B%2B-17-00599C) ![Course](https://img.shields.io/badge/IIT%20Delhi-COL216-8A2BE2)

## Overview

The simulator runs a subset of RV32I/M assembly on a 4-stage pipeline: Fetch, Decode/Dispatch, Execute/Broadcast and Commit. Instructions issue to their functional units out of program order as soon as their operands are ready. The register file and memory are still updated strictly in order through a reorder buffer (ROB). The hard part is keeping architectural state exact on every cycle: branch mispredictions and arithmetic or memory faults must never leak speculative results, and the faulting instruction has to be reported precisely.

## Highlights

- **Tomasulo-style renaming.** A register alias table (RAT) maps each architectural register to the ROB tag of its youngest in-flight producer. At dispatch, operands are read from the ARF, forwarded from a completed ROB entry, or left waiting on a tag.
- **Six pipelined execution resources.** Adder, multiplier, divider, logic unit, branch unit and a load-store queue. Each has its own reservation station and a configurable latency. Every cycle each unit starts the oldest ready entry, and results from all units are broadcast on a common data bus in the same cycle.
- **Reorder buffer with precise exceptions.** Signed 32-bit overflow, divide/remainder by zero and out-of-bounds `lw`/`sw` are detected at execute but only raised when the instruction reaches the ROB head. At that point the PC is set to the faulting instruction, the pipeline is flushed and the core halts with exactly the state of the preceding instructions.
- **Speculative execution with a branch predictor.** Each branch PC has its own 2-bit saturating counter (starting at "predict taken"), consulted at fetch and trained at commit. A misprediction found at commit flushes every reservation station, the LSQ, the ROB and the RAT, then redirects fetch.
- **In-order load-store queue.** Memory operations are issued only from the oldest LSQ entry, and stores are serialised. Store address and data are computed at execute, but memory is written only at commit.
- **Built-in assembler.** It handles data labels (`.A: 1 2 3`), code labels, comments and `offset(base)` addressing. Branch and jump labels become PC-relative offsets and data labels become absolute addresses.

## How it works

Each call to `Processor::step()` simulates one clock cycle. The stages run in reverse order (commit, execute, decode, fetch), so every stage sees the state the previous cycle left behind, as if separated by pipeline latches.

```mermaid
flowchart LR
    F[Fetch<br/>+ 2-bit predictor] --> D[Decode / Dispatch<br/>RAT lookup, ROB alloc]
    D --> RS1[Adder RS]
    D --> RS2[Mul RS]
    D --> RS3[Div RS]
    D --> RS4[Logic RS]
    D --> RS5[Branch RS]
    D --> LSQ[Load-Store Queue]
    RS1 & RS2 & RS3 & RS4 & RS5 & LSQ --> CDB((Common<br/>Data Bus))
    CDB --> ROB[Reorder Buffer]
    CDB -. wake-up .-> RS1 & RS2 & RS3 & RS4 & RS5 & LSQ
    ROB --> C[Commit<br/>ARF / Memory / flush]
```

| Component | File | Notes |
|---|---|---|
| Pipeline, RAT, ROB, commit/flush, assembler/loader | [`Processor.cpp`](COL216-2502-A2-main/Processor.cpp) | Monotonic 64-bit tags mapped to ROB slots, so a recycled slot is never mistaken for an old producer |
| Reservation stations and tag capture | [`ExecutionUnit.cpp`](COL216-2502-A2-main/ExecutionUnit.cpp) | One instance per functional unit |
| Load-store queue | [`LoadStoreQueue.cpp`](COL216-2502-A2-main/LoadStoreQueue.cpp) | In-order issue, serialised stores |
| Branch predictor | [`BranchPredictor.cpp`](COL216-2502-A2-main/BranchPredictor.cpp) | Per-PC 2-bit counters, hit/total statistics |
| Configuration and data structures | [`Basics.h`](COL216-2502-A2-main/Basics.h) | ROB size, RS sizes, unit latencies, memory size |
| Stand-alone label preprocessor | [`compiler.cpp`](COL216-2502-A2-main/compiler.cpp) | Rewrites a `.s` file with labels resolved |

Default configuration ([`Basics.h`](COL216-2502-A2-main/Basics.h)): 32 registers, 64-entry ROB, 1024-word memory. Latencies are logic 1, adder 2, multiplier 4, divider 5 and memory 4 cycles. Reservation stations hold 4 (adder, logic), 2 (multiplier, divider, branch) and 32 (LSQ) entries.

Supported instructions: `add sub addi mul div rem slt slti and or xor andi ori xori lw sw beq bne blt ble j`.

## Results

The [`programs/`](COL216-2502-A2-main/programs) folder has seven test programs (`codeN.txt`) and recorded simulator output (`ansN.txt`). The recorded output contains the final registers, memory, cycle count and branch predictor statistics. The predictor figures below come from those files.

| Program | What it exercises | Branch predictions correct |
|---|---|---|
| `code1`, `code2` | RAW and WAW dependency chains | no branches |
| `code3` | Bubble sort of 30 words (nested loops, loads/stores) | 587 / 793 |
| `code4` | Vector add `C[i] = A[i] + B[i]`, 30 elements | 29 / 30 |
| `code5` | Divide-by-zero, precise exception at instruction 9 | no branches |
| `code6` | Spigot digit computation (heavy `mul`/`div`/`rem`) | 137 / 144 |
| `code7` | 8x8 integer matrix multiply (triple loop) | 511 / 584 |

## Getting started

Prerequisites: `g++` with C++17 support and `make`.

```bash
cd COL216-2502-A2-main

# Build the simulator together with the driver (produces ./main)
make compile FILE=main.cpp

# Run a program; the loader resolves labels itself
./main programs/code4.txt

# Optionally stop after N cycles to inspect intermediate state
./main programs/code7.txt -cycles 100
```

The program prints the cycle count, the final register file, the branch predictor hit rate and the contents of memory.

`make run FILE=<prog.s>` builds the stand-alone preprocessor and **rewrites the given file in place** with labels replaced by numeric offsets. Run it on a copy.

## Project structure

```
COL216-2502-A2-main/
├── Processor.{h,cpp}        # pipeline stages, RAT, ROB, CDB, commit/flush, program loader
├── ExecutionUnit.{h,cpp}    # reservation stations per functional unit
├── LoadStoreQueue.{h,cpp}   # in-order memory unit
├── BranchPredictor.{h,cpp}  # per-PC 2-bit saturating counters
├── Basics.h                 # opcodes, config, ROB/RS entry structs
├── compiler.cpp             # label-resolving preprocessor
├── main.cpp                 # driver (course-provided)
├── Makefile
└── programs/                # test programs and recorded outputs
```

## Team & acknowledgements

Built by Atul Kumar.

Course project for COL216: Computer Architecture, IIT Delhi (2026). The course staff provided the assignment specification, the `main.cpp` driver and the class skeletons in the headers. The pipeline, renaming, ROB, LSQ, predictor and assembler logic were implemented as part of this project.
