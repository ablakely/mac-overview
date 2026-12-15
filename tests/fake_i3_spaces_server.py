#!/usr/bin/env python3
"""Minimal private i3 IPC peer for the Broadway Spaces smoke."""

import json
import socket
import struct
import sys
import time

MAGIC = b"i3-ipc"
EVENT_MASK = 0x80000000


def read_exact(stream, length):
    parts = []
    remaining = length
    while remaining:
        chunk = stream.recv(remaining)
        if not chunk:
            raise EOFError("i3 IPC client closed")
        parts.append(chunk)
        remaining -= len(chunk)
    return b"".join(parts)


def read_message(stream):
    header = read_exact(stream, 14)
    if header[:6] != MAGIC:
        raise ValueError("invalid i3 IPC magic")
    length, message_type = struct.unpack("<II", header[6:])
    payload = read_exact(stream, length)
    return message_type, payload


def write_message(stream, message_type, payload):
    header = MAGIC + struct.pack("<II", len(payload), message_type)
    stream.sendall(header + payload)


def tree(focused_name):
    edp_visible = focused_name if focused_name in ("1:web", "2:chat") else "1:web"

    def workspace(node_id, name, focused, visible):
        return {
            "id": node_id,
            "type": "workspace",
            "name": name,
            "layout": "splith",
            "focused": focused,
            "visible": visible,
            "nodes": [],
            "floating_nodes": [],
        }

    return json.dumps({
        "id": 1,
        "type": "root",
        "layout": "output",
        "nodes": [
            {
                "id": 2,
                "type": "output",
                "name": "eDP-1",
                "layout": "output",
                "nodes": [
                    workspace(3, "1:web", focused_name == "1:web",
                              edp_visible == "1:web"),
                    workspace(4, "2:chat", focused_name == "2:chat",
                              edp_visible == "2:chat"),
                ],
                "floating_nodes": [],
            },
            {
                "id": 5,
                "type": "output",
                "name": "DP-1",
                "layout": "output",
                "nodes": [workspace(6, "3:tools", focused_name == "3:tools",
                                    True)],
                "floating_nodes": [],
            },
        ],
        "floating_nodes": [],
    }).encode()


def workspaces(focused_name):
    entries = [
        (3, 1, "1:web", "eDP-1"),
        (4, 2, "2:chat", "eDP-1"),
        (6, 3, "3:tools", "DP-1"),
    ]
    output_visible = {"eDP-1": "1:web", "DP-1": "3:tools"}
    output_visible["eDP-1"] = focused_name if focused_name in (
        "1:web", "2:chat") else "1:web"
    return json.dumps([
        {
            "id": node_id,
            "num": number,
            "name": name,
            "output": output,
            "visible": output_visible[output] == name,
            "focused": focused_name == name,
            "urgent": False,
        }
        for node_id, number, name, output in entries
    ]).encode()


def expect_request(stream, expected_type):
    message_type, _ = read_message(stream)
    if message_type != expected_type:
        raise ValueError(f"expected i3 request {expected_type}, got {message_type}")


def send_snapshot(stream, focused_name):
    expect_request(stream, 4)
    write_message(stream, 4, tree(focused_name))
    expect_request(stream, 1)
    write_message(stream, 1, workspaces(focused_name))


def main(path):
    server = socket.socket(socket.AF_UNIX)
    server.bind(path)
    server.listen(2)
    try:
        events, _ = server.accept()
        with events:
            expect_request(events, 2)
            write_message(events, 2, b'{"success":true}')
            control, _ = server.accept()
            with control:
                send_snapshot(control, "1:web")
                time.sleep(0.6)
                write_message(events, EVENT_MASK, b'{"change":"focus"}')
                send_snapshot(control, "2:chat")
                while control.recv(1):
                    pass
    except (BrokenPipeError, ConnectionResetError, EOFError):
        return 0
    finally:
        server.close()
        try:
            import os
            os.unlink(path)
        except FileNotFoundError:
            pass
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: fake_i3_spaces_server.py SOCKET_PATH")
    raise SystemExit(main(sys.argv[1]))
