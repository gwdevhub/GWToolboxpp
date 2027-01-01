"""Downloads the latest Gw.exe from ArenaNet's file server and checks it against the server's checksum."""

import hashlib
import random
import socket
import struct
import zlib

import gw_inflate

LATEST_EXE_INDEX = 6


def _receive(sock, size):
    data = bytearray()
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise ConnectionError("file server closed the connection")
        data += chunk
    return bytes(data)


def _packet(sock):
    opcode, length = struct.unpack("<HH", _receive(sock, 4))
    if not 4 <= length <= 0x8004:
        raise ConnectionError("invalid packet length %d" % length)
    return opcode, _receive(sock, length - 4)


def _connect(server):
    sock = socket.create_connection(("file%d.arenanetworks.com" % server, 6112), timeout=30)
    sock.sendall(struct.pack("<BIHHIII", 1, 0, 0xF1, 0x10, 1, 0, 0))
    opcode, payload = _packet(sock)
    if opcode != 0x2F1 or len(payload) < 28:
        raise ConnectionError("invalid greeting")
    return sock, struct.unpack("<%dI" % (len(payload) // 4), payload)


def _fetch(server, file_id):
    sock, ids = _connect(server)
    with sock:
        file_id = file_id or ids[LATEST_EXE_INDEX]
        sock.sendall(struct.pack("<HHII", 0x3F2, 0xC, file_id, 0))
        opcode, payload = _packet(sock)
        while opcode >> 8 == 2:
            opcode, payload = _packet(sock)
        if opcode != 0x5F2 or len(payload) != 16:
            raise ConnectionError("unexpected file response 0x%04x" % opcode)
        _, size, compressed_size, crc = struct.unpack("<IIII", payload)
        compressed = bytearray()
        while len(compressed) < compressed_size:
            opcode, payload = _packet(sock)
            if opcode not in (0x6F2, 0x6F3):
                raise ConnectionError("unexpected data packet 0x%04x" % opcode)
            compressed += payload
            if len(compressed) < compressed_size:
                sock.sendall(struct.pack("<HHI", 0x7F3, 8, 0x4000))
    return file_id, gw_inflate.inflate(bytes(compressed), size), crc


def _retry(action):
    for attempt, server in enumerate(random.sample(range(1, 13), 12)):
        try:
            return action(server)
        except (OSError, struct.error):
            if attempt == 11:
                raise


def latest_exe_id():
    def action(server):
        sock, ids = _connect(server)
        sock.close()
        return ids[LATEST_EXE_INDEX]
    return _retry(action)


def matches(file_id, data, crc):
    return zlib.crc32(struct.pack("<I", file_id), zlib.crc32(data)) == crc


def latest_exe(directory):
    file_id = latest_exe_id()
    path = directory / str(file_id) / "Gw.exe"
    stamp = path.with_suffix(".sha256")
    if path.is_file() and stamp.is_file():
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        if digest == stamp.read_text().strip():
            return path, file_id, digest
    file_id, data, crc = _retry(lambda server: _fetch(server, file_id))
    if not matches(file_id, data, crc):
        raise RuntimeError("Gw.exe %d does not match the file server's checksum" % file_id)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    digest = hashlib.sha256(data).hexdigest()
    stamp.write_text(digest)
    return path, file_id, digest
