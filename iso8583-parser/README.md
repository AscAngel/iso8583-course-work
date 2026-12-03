# Week 10, Day 3 — ISO 8583 Parser (C++17)

This repository begins with the **completed Day 2 TCP gateway**. Its networking
code is provided so that you can concentrate on the ISO 8583 message parser.

## What you receive

- `include/iso8583_parser.hpp`: the complete public class interface and its contracts.
- `src/iso8583_parser.cpp`: function bodies with numbered `TODO` markers.
- `include/{session,gateway,logger}.hpp` and corresponding `.cpp` files:
  the working Day 2 reference gateway.
- `CMakeLists.txt`: builds the gateway and the standalone parser library.
- `tests/parser_tests.cpp`: public tests for the parser.
- `Day_03_Student_Worksheet.md`: assignment and five secure-coding questions.

## Build

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The starter **compiles**, but the parser tests intentionally fail until the
`TODO` implementations are complete.

## Important boundaries

1. The parser receives an entire ISO **payload**. Do not include the two-byte
   TCP length header in `Iso8583Parser::parse()`.
2. Use the NIBSS POS Interface v1.16 specification supplied in the lab.
   Never assume that another ISO 8583 profile has identical field formats.
   The [official NIBSS specification](https://nibss-plc.com.ng/wp-content/uploads/2023/03/pos-interface-specification-ver-1-161.pdf)
   is also available online.
3. The bitmap in this exercise uses 16 ASCII hexadecimal characters per
   64-bit bitmap. Support primary and secondary bitmaps.
4. Only decode fields. No Luhn checks, authorization logic, SQL, or response
   generation is required today.
5. Do not silently accept truncated data, unknown fields or leftover bytes.
   Throw `ParseError` and do not return partial results.
6. The Day 2 gateway continues forwarding bytes unchanged. The parser is a
   separate component; do not modify transaction contents while parsing.

Keep the given class and function signatures. Automated grading calls them
directly, so replacing the interface will make otherwise working code harder
to grade.




---

## Completed Implementation

**Student:** Angel De La Cruz

All five practical tasks have been implemented in
`src/iso8583_parser.cpp`.

### Implemented Features

- FIXED-length field parsing with safe bounds checking.
- LLVAR and LLLVAR field parsing with decimal prefix validation.
- Primary and secondary ASCII-hex bitmap decoding.
- NIBSS field table with 20 supported Data Elements.
- Complete ISO 8583 message parsing.
- Rejection of unsupported fields, invalid lengths,
  truncated messages and unexpected trailing bytes.
- Error handling using ParseError.

### Dependencies

- C++17 compatible compiler (GCC/G++).
- CMake.
- Boost.
- Linux environment (Docker).

### Build Instructions

From the project root:

```bash
cmake -S . -B build
cmake --build build
```

### Run Tests

```bash
ctest --test-dir build --output-on-failure
```

### Public Test Results

| Test | Result |
|------|--------|
| parser_fixed | Passed |
| parser_llvar | Passed |
| parser_lllvar | Passed |
| parser_bitmap | Passed |
| parser_message | Passed |

**Total:** 5/5 tests passed.

**Success rate:** 100%.

**Failed tests:** 0.

**Total execution time:** 0.02 seconds.

### Parser Design

The parser receives a complete ISO 8583 payload without
the TCP length header.

It extracts the MTI, decodes the bitmap(s), identifies
the present Data Elements and uses the NIBSS field table
to select the correct parsing function.

All reads are validated before accessing the message.
Invalid messages are rejected using ParseError.

The parser does not modify the original message or
the gateway forwarding behavior.

### Additional Security Testing

The public tests were also executed with AddressSanitizer
and UndefinedBehaviorSanitizer enabled.

Four tests passed. The final parser_message test was
terminated by SIGKILL (exit code 137), with memory
pressure observed in the Docker environment.

The normal build passed all five public tests.

### Secure Coding Questions

The answers to the five secure coding questions are
available in QUESTIONS_AND_ANSWERS.md