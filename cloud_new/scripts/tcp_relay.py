from __future__ import annotations

import argparse
import logging
import socket
import threading


LOG = logging.getLogger("tcp_relay")
BUFFER_SIZE = 64 * 1024


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Relay TCP traffic to a target host/port.")
    parser.add_argument("--listen-host", required=True)
    parser.add_argument("--listen-port", type=int, required=True)
    parser.add_argument("--target-host", required=True)
    parser.add_argument("--target-port", type=int, required=True)
    return parser.parse_args()


def close_socket(sock: socket.socket) -> None:
    try:
        sock.shutdown(socket.SHUT_RDWR)
    except OSError:
        pass
    try:
        sock.close()
    except OSError:
        pass


def pipe(src: socket.socket, dst: socket.socket, label: str) -> None:
    try:
        while True:
            data = src.recv(BUFFER_SIZE)
            if not data:
                break
            dst.sendall(data)
    except OSError as exc:
        LOG.debug("pipe closed: %s error=%s", label, exc)
    finally:
        close_socket(src)
        close_socket(dst)


def handle_client(client: socket.socket, client_addr: tuple[str, int], target_host: str, target_port: int) -> None:
    try:
        target = socket.create_connection((target_host, target_port), timeout=10.0)
        # 连接阶段需要超时；转发阶段必须阻塞等待，AI 推理/TTS 可能超过 10 秒才有下行数据。
        target.settimeout(None)
        client.settimeout(None)
    except OSError as exc:
        LOG.warning("target connect failed: client=%s target=%s:%d error=%s", client_addr, target_host, target_port, exc)
        close_socket(client)
        return

    LOG.info("accepted client=%s target=%s:%d", client_addr, target_host, target_port)
    up = threading.Thread(target=pipe, args=(client, target, "client->target"), daemon=True)
    down = threading.Thread(target=pipe, args=(target, client, "target->client"), daemon=True)
    up.start()
    down.start()
    up.join()
    down.join()
    LOG.info("closed client=%s", client_addr)


def main() -> None:
    args = parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s: %(message)s")

    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as server:
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind((args.listen_host, args.listen_port))
        server.listen()
        LOG.info(
            "relay listening on %s:%d -> %s:%d",
            args.listen_host,
            args.listen_port,
            args.target_host,
            args.target_port,
        )

        while True:
            client, client_addr = server.accept()
            thread = threading.Thread(
                target=handle_client,
                args=(client, client_addr, args.target_host, args.target_port),
                daemon=True,
            )
            thread.start()


if __name__ == "__main__":
    main()
