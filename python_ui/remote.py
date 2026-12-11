"""Віддалений режим: гра двох людей з різних комп'ютерів через TCP.

Архітектура (рушій лишається один і не знає про мережу):

    ХОСТ (білі)                                   ГІСТЬ (чорні)
    GUI ─► HostSession ─► EngineAdapter ─► chess_engine.exe
              ▲   │  (TCP, JSON-рядки)               ▲
              │   └──────────────────────────────►  RemoteEngineAdapter ◄─ GUI
              └─── команди гостя ◄──────────────────┘

* Рушій працює лише у хоста. Гість має «віддалений рушій»: RemoteEngineAdapter з тим самим
  інтерфейсом, що й локальний EngineAdapter (start/stop/send), тому GUI майже не міняється.
* Усі команди проходять через HostSession.execute() під одним замком, тобто рушій отримує їх
  строго по черзі, а черговість гравців перевіряється тут, на сервері (гість не може зайти за білих).
* Після кожного ходу хоста новий стан надсилається гостю повідомленням {"push": стан};
  після ходу гостя про нього дізнається GUI хоста через колбек on_remote_state.

Протокол: один JSON на рядок. Гість -> хост: звичайні команди рушія (move, skip, pick_buff, state).
Хост -> гість: відповідь на команду, або {"hello": {"color": "black"}}, або {"push": {...стан...}}.
"""
from __future__ import annotations

import json
import queue
import socket
import threading
from typing import Callable, Optional

from engine_adapter import EngineAdapter, EngineError

DEFAULT_PORT = 5555
HOST_ROLE, GUEST_ROLE = "white", "black"          # хост грає білими, гість чорними
GAME_COMMANDS = {"move", "skip", "pick_buff", "state"}
HOST_ONLY_COMMANDS = {"new_game"}


def active_color(state: Optional[dict]) -> Optional[str]:
    """Чий зараз вибір: власник бафа під час драфту, інакше той, чия черга ходити."""
    if not state:
        return None
    if state.get("phase") == "draft" and state.get("draft"):
        return state["draft"].get("color")
    return state.get("turn")


def local_addresses() -> list[str]:
    """IP-адреси цього ПК, які можна назвати другові (LAN, VPN)."""
    found: list[str] = []
    try:
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.connect(("10.255.255.255", 1))       # нічого не надсилається
        found.append(probe.getsockname()[0])
        probe.close()
    except OSError:
        pass
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            address = info[4][0]
            if address not in found and not address.startswith("127."):
                found.append(address)
    except OSError:
        pass
    return found or ["127.0.0.1"]


def _error(message: str) -> dict:
    return {"status": "error", "message": message}


class HostSession:
    """Серверна частина: володіє рушієм і одним гостем (після розриву можна підключитися знову)."""

    def __init__(self, adapter: EngineAdapter, port: int = DEFAULT_PORT,
                 on_remote_state: Optional[Callable[[dict], None]] = None,
                 on_guest_changed: Optional[Callable[[bool, str], None]] = None):
        self._adapter = adapter
        self._port = port
        self._on_remote_state = on_remote_state or (lambda state: None)
        self._on_guest_changed = on_guest_changed or (lambda connected, who: None)
        self._engine_lock = threading.Lock()
        self._send_lock = threading.Lock()
        self._server: Optional[socket.socket] = None
        self._guest: Optional[socket.socket] = None
        self._guest_name = ""
        self._last_state: Optional[dict] = None
        self._stopped = False

    # ------------------------------------------------------------ життєвий цикл

    @property
    def port(self) -> int:
        return self._port

    @property
    def guest_connected(self) -> bool:
        return self._guest is not None

    def start(self) -> None:
        server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            server.bind(("0.0.0.0", self._port))
        except OSError as exc:
            server.close()
            raise EngineError(f"Не вдалося відкрити порт {self._port}: {exc}") from exc
        server.listen(1)
        self._port = server.getsockname()[1]       # порт 0 -> система вибирає вільний
        self._server = server
        self._stopped = False
        threading.Thread(target=self._accept_loop, daemon=True).start()

    def stop(self) -> None:
        self._stopped = True
        for sock in (self._guest, self._server):
            if sock is not None:
                try:
                    sock.close()
                except OSError:
                    pass
        self._guest = self._server = None

    # ------------------------------------------------------------ команди

    def execute(self, role: str, payload: dict) -> dict:
        """Єдина точка входу команд (і від хоста, і від гостя)."""
        command = payload.get("cmd", "?")
        allowed = GAME_COMMANDS | (HOST_ONLY_COMMANDS if role == HOST_ROLE else set())
        if command not in allowed:
            return _error("Ця команда недоступна у віддаленій грі.")
        with self._engine_lock:
            if command in ("move", "skip", "pick_buff"):
                if self._last_state is not None and active_color(self._last_state) != role:
                    return _error("Зараз не ваша черга.")
            response = self._adapter.send(payload)
            if response.get("status") == "ok" and "board" in response:
                self._last_state = response
                if role == HOST_ROLE:
                    self._push(response)
                elif command != "state":
                    self._on_remote_state(response)
            return response

    def current_state(self) -> Optional[dict]:
        return self._last_state

    # ------------------------------------------------------------ мережа

    def _push(self, state: dict) -> None:
        self._write(self._guest, {"push": state})

    def _write(self, sock: Optional[socket.socket], message: dict) -> None:
        if sock is None:
            return
        data = (json.dumps(message) + "\n").encode("utf-8")
        with self._send_lock:
            try:
                sock.sendall(data)
            except OSError:
                pass                                # розрив побачить потік читання гостя

    def _accept_loop(self) -> None:
        while not self._stopped and self._server is not None:
            try:
                sock, address = self._server.accept()
            except OSError:
                return
            if self._guest is not None:             # вже є гість: другого не пускаємо
                self._write(sock, _error("Гра вже має другого гравця."))
                sock.close()
                continue
            self._guest = sock
            self._guest_name = f"{address[0]}:{address[1]}"
            threading.Thread(target=self._serve_guest, args=(sock,), daemon=True).start()

    def _serve_guest(self, sock: socket.socket) -> None:
        self._on_guest_changed(True, self._guest_name)
        try:
            self._write(sock, {"hello": {"color": GUEST_ROLE}})
            with self._engine_lock:
                try:
                    state = self._adapter.send({"cmd": "state"})
                    if state.get("status") == "ok":
                        self._last_state = state
                except EngineError:
                    state = None
            if state:
                self._write(sock, {"push": state})
            reader = sock.makefile("r", encoding="utf-8", newline="\n")
            for line in reader:
                line = line.strip()
                if not line:
                    continue
                try:
                    payload = json.loads(line)
                    response = self.execute(GUEST_ROLE, payload)
                except json.JSONDecodeError:
                    response = _error("Некоректний JSON.")
                except EngineError as exc:
                    response = _error(str(exc))
                self._write(sock, response)
        except OSError:
            pass
        finally:
            if self._guest is sock:
                self._guest = None
            try:
                sock.close()
            except OSError:
                pass
            if not self._stopped:
                self._on_guest_changed(False, self._guest_name)


class RemoteEngineAdapter:
    """Клієнтський «рушій»: ті самі start/stop/send, що й у EngineAdapter, але через TCP."""

    TIMEOUT = 10.0

    def __init__(self, host: str, port: int = DEFAULT_PORT,
                 on_push: Optional[Callable[[dict], None]] = None,
                 on_closed: Optional[Callable[[], None]] = None):
        self._host, self._port = host, port
        self._on_push = on_push or (lambda state: None)
        self._on_closed = on_closed or (lambda: None)
        self._sock: Optional[socket.socket] = None
        self._answers: "queue.Queue[Optional[dict]]" = queue.Queue()
        self._lock = threading.Lock()
        self._closing = False
        self._hello = threading.Event()
        self.color = GUEST_ROLE

    def start(self) -> None:
        try:
            self._sock = socket.create_connection((self._host, self._port), timeout=5)
        except OSError as exc:
            raise EngineError(f"Не вдалося підключитися до {self._host}:{self._port}\n{exc}") from exc
        self._sock.settimeout(None)
        self._closing = False
        self._answers = queue.Queue()
        self._hello.clear()
        threading.Thread(target=self._read_loop, args=(self._sock,), daemon=True).start()
        # Хост одразу вітає гостя; якщо натомість прийшла помилка (місця немає), повідомляємо про неї.
        deadline_ok = self._hello.wait(timeout=3)
        if not deadline_ok:
            refusal = None if self._answers.empty() else self._answers.get_nowait()
            self.stop()
            text = refusal.get("message") if isinstance(refusal, dict) else "Хост не відповів."
            raise EngineError(text)

    def stop(self) -> None:
        self._closing = True
        sock, self._sock = self._sock, None
        if sock is not None:
            try:
                sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            sock.close()

    def restart(self) -> None:
        self.stop()
        self.start()

    def is_running(self) -> bool:
        return self._sock is not None

    def send(self, payload: dict, timeout: Optional[float] = None) -> dict:
        with self._lock:
            if self._sock is None:
                raise EngineError("З'єднання з хостом закрите.")
            try:
                self._sock.sendall((json.dumps(payload) + "\n").encode("utf-8"))
            except OSError as exc:
                raise EngineError(f"Не вдалося надіслати команду хосту: {exc}") from exc
            try:
                answer = self._answers.get(timeout=timeout or self.TIMEOUT)
            except queue.Empty:
                raise EngineError("Хост не відповів вчасно.") from None
            if answer is None:
                raise EngineError("Хост розірвав з'єднання.")
            return answer

    def _read_loop(self, sock: socket.socket) -> None:
        try:
            for line in sock.makefile("r", encoding="utf-8", newline="\n"):
                line = line.strip()
                if not line:
                    continue
                try:
                    message = json.loads(line)
                except json.JSONDecodeError:
                    continue
                if "push" in message:
                    self._on_push(message["push"])
                elif "hello" in message:
                    self.color = message["hello"].get("color", GUEST_ROLE)
                    self._hello.set()
                else:
                    self._answers.put(message)
        except OSError:
            pass
        finally:
            self._answers.put(None)                 # будить send(), що чекає відповіді
            if not self._closing:
                self._on_closed()
