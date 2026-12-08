# Network Troubleshooting Report – Week 11 - Day 2

**By:** Luis Angel De La Cruz Ascencio  
**Assignment:** Network Troubleshooting  
**Environment:** Docker, Linux, C++17, CMake, SQLite and Python

## 1. Initial Symptom and Reproduction

### Reported Symptom

The client can communicate directly with the authorizer without any problems. However, when the same requests are sent through the gateway, the client doesn't receive the expected response.

All processes remain running and TCP connections are established. Locally rejected transactions still receive a response, so the problem seems to be related to the communication between the gateway and the authorizer.

### Environment Setup

First, I created a Python virtual environment, installed the simulator dependencies and compiled the gateway in Debug mode.

```bash
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r simulator/requirements.txt

cmake -S gateway -B gateway/build -DCMAKE_BUILD_TYPE=Debug
cmake --build gateway/build -j2
ctest --test-dir gateway/build --output-on-failure

python gateway/tools/init_database.py --db gateway/lab.sqlite
```

### Direct Communication

Before reproducing the defect, I wanted to make sure that the communication between the client and the authorizer without the gateway was actually working correctly.

I started the authorizer with the virtual environment activated:

```bash
python simulator/server.py \
  --host 127.0.0.1 \
  --port 8583 \
  --spec simulator/specs/nibss-v1.16.json \
  --rules simulator/rules/nibss-rules.json \
  --framing binary-2 \
  --timeout 300
```

In another terminal, I activated the virtual environment and started the client:

```bash
python simulator/client.py \
  --host 127.0.0.1 \
  --port 8583 \
  --spec simulator/specs/nibss-v1.16.json \
  --rules simulator/client-rules/network-sign-on.json \
  --framing binary-2 \
  --timeout 40
```

Since I was using `network-sign-on.json`, I expected an `0800-0810` exchange, which I successfully received.

![Successful direct communication](image.png)

### Communication through Gateway

I then started the gateway using:

```bash
ISO8583_DB_PATH="$PWD/gateway/lab.sqlite" \
ISO8583_UPSTREAM_TIMEOUT_MS=30000 \
gateway/build/gateway 127.0.0.1:8584 127.0.0.1:8583
```

I increased the upstream timeout to 30 seconds to have more time to inspect the connections during the investigation.

To reproduce the defect, I executed the same client command, changing the port from `8583` to `8584`.

```bash
python simulator/client.py \
  --host 127.0.0.1 \
  --port 8584 \
  --spec simulator/specs/nibss-v1.16.json \
  --rules simulator/client-rules/network-sign-on.json \
  --framing binary-2 \
  --timeout 40
```

This time, the client did not receive the expected response. Instead, I received the error:

```text
CLIENT CONNECTION ERROR: connection closed before the complete frame arrived
```

![Communication failure through the gateway](image-4.png)

This confirmed that the same type of request worked directly with the authorizer but failed when going through the gateway.

## 2. Diagnostic Investigation

### Process and Socket Inspection

Before looking at the source code, I wanted to make sure that both the gateway and the authorizer were running and listening on their expected ports.

In a fourth terminal, I executed:

```bash
ps -eo pid,ppid,stat,etime,args
ss -ltnp
```

I found that the gateway had PID `23114` and was listening on port `8584`, while the authorizer had PID `15253` and was listening on port `8583`.

While the client was waiting for a response from the gateway, I executed:

```bash
ss -tanp '( sport = :8584 or dport = :8584 or sport = :8583 or dport = :8583 )'
```

![Active TCP connections during the failure](image-3.png)

With these results, I confirmed that both TCP connections were in `ESTAB` state:

- Client to gateway.
- Gateway to authorizer.

The `Recv-Q` and `Send-Q` values were also zero at the moment of inspection.

At this point, both TCP connections were established correctly, but the client was still not receiving a complete ISO 8583 frame, so the problem was happening after the connections were established.

### System Call Inspection with strace

I first tried to attach `strace` to the running gateway, but due to Docker restrictions, I received an `Operation not permitted` error.

Instead, I stopped the gateway and started it directly under `strace`, saving the results in `trace.log`.

```bash
ISO8583_DB_PATH="$PWD/gateway/lab.sqlite" \
ISO8583_UPSTREAM_TIMEOUT_MS=30000 \
strace -f -yy -tt -T \
-e trace=network,close,poll,ppoll,select,pselect6,epoll_wait,read,write \
-o trace.log \
gateway/build/gateway 127.0.0.1:8584 127.0.0.1:8583
```

I sent the same request again and used the following command in the diagnostics terminal to inspect the system calls:

```bash
tail -f trace.log
```

![System calls captured during the failure](image-5.png)

With these results, I noticed that the gateway received the request from the client in two parts:

- A 2-byte length header represented as `\0<`.
- A 60-byte ISO 8583 payload.

I also confirmed that the gateway successfully connected to the authorizer. Although `connect()` initially returned `EINPROGRESS`, the following `getsockopt()` call returned `SO_ERROR = 0`, confirming that the connection was established.

However, when looking at the `sendto()` call, I noticed that the length header had changed from `\0<` to `\0>`.

To understand the difference, I converted both hexadecimal values to decimal:

```bash
printf '%d\n' 0x3C 0x3E
```

| Frame information | Received from client | Sent to authorizer |
|---|---:|---:|
| Length header (hex) | `00 3C` | `00 3E` |
| Declared payload length | 60 bytes | 62 bytes |
| Actual payload length | 60 bytes | 60 bytes |
| Total frame size | 62 bytes | 62 bytes |

The gateway received a complete frame of 62 bytes, consisting of a 2-byte header and a 60-byte payload.

However, when forwarding the request, the gateway declared a payload length of 62 bytes while still sending only 60 bytes of actual payload.

This led me to the assumption that the gateway was including the two bytes of the header when calculating the payload length.

If true, the authorizer would expect 62 bytes of payload but would only receive 60, leaving it waiting for two additional bytes while the gateway was waiting for a response.

The following system call supported this hypothesis:

```text
poll([{fd=13, events=POLLIN}], 1, 29999)
= 0 (Timeout) <30.030219>
```

The gateway waited approximately 30 seconds for a response from the authorizer before reaching its timeout and closing both sockets.

I also checked the authorizer logs and compared their timestamps with the `strace` results, so I decided to investigate how the gateway was preparing the frame before sending it to the authorizer.

## 3. Root Cause and Correction

### Root Cause

By analyzing `gateway/src/session.cpp`, I found the function `prepare_upstream_frame()` and compared it with the functions `framed()` and `encode_frame()`.

```cpp
std::string prepare_upstream_frame(const std::string& message) {
    const std::string_view body(message.data()+2,message.size()-2);
    return encode_frame(body,message.size());
}
```

![Original framing logic](image-7.png)

I noticed that the function correctly removes the first two bytes of the message to obtain the payload, but, when calling `encode_frame()`, it uses the length of the complete message instead of the length of the payload.

In the request I was investigating:

- `message.size()` was 62 bytes.
- `body.size()` was 60 bytes.

This explained the difference of two bytes that I previously found using `strace`.

Because the authorizer expects the length header to represent only the payload size, the incorrect header causes it to wait for additional bytes that never arrive. Meanwhile, the gateway waits for the authorizer's response until its timeout is reached.

This also explains why locally rejected transactions still worked, since they use the existing `framed()` function, which calculates the payload length correctly.

### Minimal Correction

To fix the problem, I stopped the gateway and modified the `prepare_upstream_frame()` function.

**Before:**

```cpp
return encode_frame(body,message.size());
```

**After:**

```cpp
return encode_frame(body,body.size());
```

I decided to make this minimal change because the payload was already being extracted correctly. The only problem was the value being used to create the length header.

I verified the correction using:

```bash
git diff -- gateway/src/session.cpp
```

![Minimal correction to the upstream frame](image-8.png)

## 4. Final Test Results

### Rebuild and Unit Testing

After fixing the defect, I rebuilt the gateway and executed the unit tests again to make sure that my change did not affect the existing tests.

```bash
cmake --build gateway/build -j2
ctest --test-dir gateway/build --output-on-failure
```

![Final compilation and unit tests](image-9.png)

All unit tests passed successfully.

### Defect Retesting

Before testing the correction, I restored the original upstream timeout by removing the temporary environment variable:

```bash
unset ISO8583_UPSTREAM_TIMEOUT_MS

ISO8583_DB_PATH="$PWD/gateway/lab.sqlite" \
gateway/build/gateway 127.0.0.1:8584 127.0.0.1:8583
```

I executed the same client command that previously failed:

```bash
python simulator/client.py \
  --host 127.0.0.1 \
  --port 8584 \
  --spec simulator/specs/nibss-v1.16.json \
  --rules simulator/client-rules/network-sign-on.json \
  --framing binary-2 \
  --timeout 40
```

![Successful communication through the corrected gateway](image-11.png)

This time the client received the expected `0810` response succesfully, confirming that the problem was corrected without increasing the upstream timeout.

### Regression Testing

I also wanted to make sure that locally rejected transactions were still working correctly.

For this test, I expected an `0110` response with response code `14` (Invalid Card Number).

```bash
python simulator/client.py \
  --host 127.0.0.1 \
  --port 8584 \
  --spec simulator/specs/nibss-v1.16.json \
  --rules simulator/client-rules/authorization-invalid-luhn.json \
  --framing binary-2 \
  --timeout 40
```

![Successful local rejection](image-13.png)

The client received the expected decline response, confirming that the local rejection functionality was preserved.

### Public Checks

Finally, I executed the supplied public checks:

```bash
python tests/test_public.py gateway/build/gateway
```

![Final public check results](image-14.png)

Both checks passed:

```text
PASS direct authorizer exchange
PASS gateway-mediated exchange
```

### Results Summary

| Test | Final result |
|---|---|
| CTest | PASS |
| Direct authorizer communication | PASS |
| Gateway-mediated communication | PASS |
| Local rejection (RC 14) | PASS |
| Public checks | PASS |

By using `ps`, `ss`, `strace` and application logs, I could isolate the problem before looking at the source code. The defect was caused by an incorrect payload length calculation and was corrected by changing only one argument.

The final tests confirmed that the gateway can now forward requests correctly while preserving its existing functionality.