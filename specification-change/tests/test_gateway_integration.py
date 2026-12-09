import socket
import threading

forwarded = []

def message(mti, fields):
    bitmap = sum(1 << (64 - de) for de in fields)
    payload = mti + f"{bitmap:016X}"

    for de, value in sorted(fields.items()):
        if de == 2:
            payload += f"{len(value):02d}"
        payload += value

    return payload.encode()

def read_exact(sock, size):
    data = b""
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise ConnectionError("Incomplete frame")
        data += chunk
    return data

def send_frame(sock, payload):
    sock.sendall(len(payload).to_bytes(2, "big") + payload)

def read_frame(sock):
    size = int.from_bytes(read_exact(sock, 2), "big")
    return read_exact(sock, size)

def authorizer(server):
    conn, _ = server.accept()
    with conn:
        for request, response in expected_forwarding:
            actual = read_frame(conn)
            forwarded.append(actual)
            if actual != request:
                return
            send_frame(conn, response)

def test(name, client, mti, fields, response_mti, code):
    send_frame(client, message(mti, fields))
    response = read_frame(client)
    assert response[:4].decode() == response_mti, name
    assert response[-2:].decode() == code, name
    print("PASS:", name)

base = {
    2: "4111111111111111",
    4: "000000002500",
    11: "123456",
    13: "1209",
    37: "123456789012",
    42: "MERCHANT0000001"
}

valid = {**base, 14: "9912"}
expired = {**base, 14: "0001"}
advice = {13: "1209", 14: "0001"}

expected_forwarding = [
    (
        message("0100", valid),
        message("0110", {
            11: "123456",
            13: "1209",
            37: "123456789012",
            39: "00"
        })
    ),
    (
        message("0220", advice),
        message("0230", {13: "1209", 39: "00"})
    )
]

with socket.socket() as server:
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(("127.0.0.1", 8501))
    server.listen()

    worker = threading.Thread(target=authorizer, args=(server,), daemon=True)
    worker.start()

    with socket.create_connection(("127.0.0.1", 8500), timeout=5) as client:
        test("Expired authorization", client, "0100", expired, "0110", "54")
        test("Expired financial", client, "0200", expired, "0210", "54")
        test("Expired administrative", client, "0600", expired, "0610", "54")
        test("Invalid date", client, "0100", {**valid, 13: "0230"}, "0110", "30")
        test("Existing amount rule", client, "0100", {**valid, 4: "000001000000"}, "0110", "61")
        test("Valid authorization", client, "0100", valid, "0110", "00")
        test("Exempt advice", client, "0220", advice, "0230", "00")

    worker.join(timeout=5)

    assert forwarded == [req for req, _ in expected_forwarding]
    print("PASS: Rejected requests were not forwarded")
    print("All 8 integration checks passed")