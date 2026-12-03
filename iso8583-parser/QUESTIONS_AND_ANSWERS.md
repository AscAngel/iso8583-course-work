# Week 10, Day 3 — ISO 8583 Parser

**Student:** Angel De La Cruz

## Secure Coding Questions (25 points)

Answer in your own words. Each question is worth **5 points**.

### Question 1 — Fixed-Length Fields (5 points)

A FIXED field contains only five bytes, but its specification requires six.
Why is it unsafe to call **`substr(offset, 6)`** without first checking the
remaining length? Describe a safe bounds check.

**Answer:** Because substr might return fewer bytes than requested, causing the parser to accept an incomplete field and moving the offset beyond the message. A safe bound check might be to verify that the offset is valid and that the remaining bytes are sufficient.

---

### Question 2 — Integer Overflow (5 points)

Why can **`if (offset + length > wire.size())`** be an unsafe bounds check
when **`offset`** and **`length`** use **`std::size_t`**?
Write an equivalent check that avoids integer overflow.
Because there might be bytes

**Answer:** Because std::size_t is an unsigned int type. If the offset + length exceeds its maximum, the result starts with 0 again, allowing an invalid bounds check to pass. A safer check is validating the offset first and comparing the requested length with the remaining bytes later.


---

### Question 3 — Stack Buffer Overflow (5 points)

A function copies 24 incoming bytes into **`char buffer[16]`**.
Explain the memory-safety violation and how memory corruption might,
under some conditions, lead to arbitrary code execution.
Name one coding-level defense.

**Answer:** It's an stack buffer overflow. The additional 8 bytes are written outside the buffer and might corrupt control information. An attacker might take advantage of this and manipulate the program's execution flow to cause arbitrary code execution. One possible coding-level defense migth be to validate the incoming length against the buffer capacity before copying.


---

### Question 4 — Unsafe Memory Copy (5 points)

A parser allocates **`std::vector<char> buffer(32)`** and then calls
**`std::memcpy(buffer.data(), input, declared_length)`**, where
**`declared_length`** comes from the incoming message.
Identify the buffer overflow risk and explain which checks must
happen before the copy.

**Answer:** declared_length comes from an untrusted message and could be larger than the vector's capacity. Also, memcpy() doesn't do bounds checking, so this could cause a buffer overflow. Before copying, the parser must validate that the length doesn't exceeds the destination buffer size, the available input bytes or the maximum allow by spec. 


---

### Question 5 — Format-String Injection (5 points)

A developer writes **`std::printf(received_text)`** to log an ISO 8583 field.
Explain how an attacker could abuse this format-string injection mistake.
Why is **`std::printf("%s", received_text)`** safer, and what additional
precautions are needed when logging untrusted strings?

**Answer:** Using received_text might allow an attacker to include format specifiers that printf() could interpret as instructions, so this could cause memory corruption or application crashes. Instead, using printf("%s", received_text) is safer because the format is controlled by the developer and the input is treated only as text. Some possible additional precautions might be masking sensitive data, removing control characters or making sure that the string is correctly terminated.