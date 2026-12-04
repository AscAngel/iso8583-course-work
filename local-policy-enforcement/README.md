# Week 10 Day 5 - Local Policy Enforcement

## Description

This project extends the Day 4 TCP gateway by adding local policy validations for ISO 8583 transactions.

The gateway validates the transaction amount, PAN using the Luhn algorithm, and merchant registration in the SQLite database.

If a transaction fails a validation, the gateway generates a local decline response. Otherwise, the request is forwarded to the authorizer.

## Policy Rules

- Amount below 1,000,000 minor units (61).
- Valid PAN using Luhn (14).
- Authorized merchant in the database (03).
- Missing required fields (30).

The first failed validation determines the response code after checking the required fields.

## Build

From the repository root:

```bash
cd local-policy-enforcement/day05_codec_only
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j2
```

## Database Initialization

From the `day05_codec_only` directory:

```bash
python3 tools/init_database.py --db /tmp/day05-transactions.sqlite
export ISO8583_DB_PATH=/tmp/day05-transactions.sqlite
```

## Run the Gateway

```bash
./build/gateway 0.0.0.0:8500 127.0.0.1:8600
```

For manual testing, an upstream authorizer must be running on port 8600 and a client must connect to port 8500.

## Configuration

- `ISO8583_DB_TIMEOUT_MS`: 400 ms by default.
- `ISO8583_UPSTREAM_TIMEOUT_MS`: 5000 ms by default.

## Testing

From the `local-policy-enforcement` directory:

```bash
python3 public_tests/test_day05_gateway.py --gateway ./day05_codec_only/build/gateway
```

The public tests automatically start the gateway and initialize temporary databases. No manual setup is required after building.

To run the previous regression tests:

```bash
ctest --test-dir day05_codec_only/build --output-on-failure
```

## Results

- Day 5 public tests: 8/8 passed.
- Previous regression tests: 13/15 passed.

Two previous tests failed because they expect behavior that conflicts with the Day 5 implementation.

## Questions and Answers

See `QUESTIONS_AND_ANSWERS.md`.</Writing