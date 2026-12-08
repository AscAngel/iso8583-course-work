# Debug Report – Week 11 - Day 1

**By:** Luis Angel De La Cruz Ascencio  
**Assignment:** Debugging Fundamentals  
**Environment:** Docker, Linux, C++17, CMake, SQLite and GDB 13.1

## 1. Initial Symptom and Reproduction

The payment gateway correctly rejects authorization requests that do not meet its local validation rules. The client receives a valid ISO 8583 decline response with the appropriate DE39 response code, and the request is not forwarded to the upstream authorizer.

However, the corresponding transaction record in SQLite remains in `PENDING` status instead of transitioning to `DECLINED`.

First, I compiled the project in Debug mode and executed the unit tests:

```bash
cmake -S gateway -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

Then, I executed both acceptance scenarios to reproduce the defect:

```bash
python3 week11/day01/test_acceptance.py \
  build/gateway gateway/schema.sql --scenario normal

python3 week11/day01/test_acceptance.py \
  build/gateway gateway/schema.sql --scenario local
```

![Initial acceptance test results](image-1.png)

The normal scenario passed, but the local scenario failed because the transaction status was not updated correctly.

## 2. GDB Investigation

Before starting the investigation with GDB, these three hypotheses came up:

1. The function that updates the transaction status is never called.
2. The function is called, but it receives incorrect parameters.
3. The gateway attempts to update the database, but the operation does not succeed.

I opened GDB and explored the functions available in the `Session` and `Database` classes:

```bash
gdb build/gateway
```

```gdb
info functions ^payment_gateway::Session::
info functions ^payment_gateway::Database::
list payment_gateway::Session::record_transaction
```

By analyzing `record_transaction()`, I realized that the initial `PENDING` status was intentional and that the SQL `UPDATE` query for `APPROVED` and `DECLINED` transactions was already implemented.

I decided to investigate this function because it was responsible for persisting transaction information.

### Inspecting the Request

I created a temporary SQLite database and configured the gateway to run inside GDB:

```bash
sqlite3 /tmp/w11d1-debug.sqlite < gateway/schema.sql
```

```gdb
break payment_gateway::Session::record_transaction
set args 127.0.0.1:8500 127.0.0.1:8600
set environment ISO8583_DB_PATH /tmp/w11d1-debug.sqlite
run
```

In a second terminal, I used the helper functions from the supplied acceptance test to send an authorization request that should be rejected because of its amount.

When the program reached the breakpoint, I used the following commands:

```gdb
backtrace
info args
print direction
print msg.mti
print msg.fields[11]
print database_
```

I confirmed that the database pointer was not null and that the request contained the expected values:

| Variable | Observed value |
|---|---|
| `direction` | `"request"` |
| MTI | `"0100"` |
| STAN | `"005001"` |

The `backtrace` command also showed that `record_transaction()` was called by `Session::start()`.

I used `next` to inspect `is_request`, which returned `true`. Then, I used `finish` to return to the caller and `list` to see what instructions would be executed next.

```gdb
next
next
print is_request
finish
list
```

![Returning to Session::start](image-8.png)

I also queried SQLite and confirmed that the transaction had been successfully inserted with `PENDING` status, which was still expected at this point.

### Investigating the Decline Response

By using `list`, I noticed something unusual in lines 302 and 303:

```cpp
record_transaction(request,"request");
record_transaction(response,"request");
```

The program was trying to record a response while identifying it as a request. I thought this could prevent the response MTI from matching any of the supported request MTIs, but I needed to prove it.

I used `step` to enter the function again and inspected the arguments:

```gdb
step
print direction
print msg.mti
print msg.fields[39]
```

![Incorrect classification of the decline response](image-10.png)

The response contained the correct MTI (`0110`) and response code (`61`), but its direction was `"request"`.

I used `next` until `is_request` was initialized and created another breakpoint at line 68 to verify my hypothesis.

```gdb
break session.cpp:68
continue
print operation
print is_request
print msg.mti
```

![Confirmation of the incorrect operation](image-11.png)

The observed values were:

| Variable | Observed value |
|---|---|
| `operation` | `nullptr` |
| `is_request` | `true` |
| `msg.mti` | `"0110"` |

This confirmed that the function returned early because no matching operation was found, preventing the SQL `UPDATE` query from being executed.

After allowing the gateway to continue, I confirmed that the client received an `0110` response with response code `61`. However, when I queried the database again, the transaction was still in `PENDING` status.

```bash
sqlite3 /tmp/w11d1-debug.sqlite "SELECT stan, rrn, status, outcome_code FROM transactions WHERE stan='005001';"
```

![Transaction remains in PENDING status](image-14.png)

## 3. Root Cause and Correction

The root cause was an incorrect argument passed to `record_transaction()` in `gateway/src/session.cpp`, line 303.

The decline response was being identified as a request, causing `is_request` to be `true`. Because of this, the response MTI (`0110`) was compared against the supported request MTIs (`0100`, `0200`, `0220` and `0420`).

No matching operation was found, so `operation` remained `nullptr`, and the following condition caused an early return:

```cpp
if(!operation)return;
```

As a result, the SQL `UPDATE` query was never executed, leaving the transaction in `PENDING` status.

To fix this, I changed the second argument from `"request"` to `"response"`.

**Before:**

```cpp
record_transaction(response,"request");
```

**After:**

```cpp
record_transaction(response,"response");
```

With this correction, `is_request` becomes `false`, allowing the function to recognize the response MTI and execute the existing database update logic.

I only changed one function argument because the rest of the logic was already implemented correctly. There was no need to modify the database schema, parser, validation rules or acceptance tests.

I verified my change using:

```bash
git diff -- gateway/src/session.cpp
```

![Minimal code correction](image-15.png)

## 4. Final Test Results

After applying the correction, I rebuilt the gateway and executed the unit tests again:

```bash
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

![Final build and CTest results](image-16.png)

All unit tests passed successfully.

I also executed both acceptance scenarios again:

```bash
python3 week11/day01/test_acceptance.py \
  build/gateway gateway/schema.sql --scenario normal

python3 week11/day01/test_acceptance.py \
  build/gateway gateway/schema.sql --scenario local
```

![Final acceptance test results](image-17.png)

| Test | Final result |
|---|---|
| CTest | PASS |
| Normal scenario (Regression Testing) | PASS |
| Local scenario (Defect Retesting) | PASS |

Both acceptance scenarios passed after the correction, confirming that locally rejected transactions were now correctly updated in the database without affecting normal authorization requests.