"""Казкові шахи — графічний інтерфейс (PyQt6). Усі правила живуть у C++ рушії; тут лише показ і введення."""
from __future__ import annotations

import os
import sys
from typing import Optional

from PyQt6.QtCore import QTimer, pyqtSignal
from PyQt6.QtGui import QAction, QFont
from PyQt6.QtWidgets import (
    QApplication, QHBoxLayout, QInputDialog, QDialog, QDialogButtonBox, QFormLayout, QLineEdit, QSpinBox, QLabel, QListWidget, QMainWindow,
    QMessageBox, QPushButton, QTextBrowser, QVBoxLayout, QWidget,
)
from html import escape

from board_widget import ChessBoardWidget
from buff_dialogs import BuffDraftDialog, MoveOptionDialog
from engine_adapter import EngineAdapter, EngineError
import i18n
from promotion_dialog import PromotionDialog
from remote import (DEFAULT_PORT, GUEST_ROLE, HOST_ROLE, HostSession, RemoteEngineAdapter,
                    active_color, local_addresses)

PIECES_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "Pieces")

GLYPHS = {
    "wK": "♔", "wQ": "♕", "wR": "♖", "wB": "♗", "wN": "♘", "wP": "♙",
    "bK": "♚", "bQ": "♛", "bR": "♜", "bB": "♝", "bN": "♞", "bP": "♟",
}


class ConnectDialog(QDialog):
    """Адреса й порт хоста для підключення гостя."""

    def __init__(self, parent=None):
        super().__init__(parent)
        self.setWindowTitle("Підключитися до гри")
        form = QFormLayout(self)
        self.host_edit = QLineEdit("127.0.0.1")
        self.port_edit = QSpinBox()
        self.port_edit.setRange(1, 65535)
        self.port_edit.setValue(DEFAULT_PORT)
        form.addRow("IP-адреса хоста:", self.host_edit)
        form.addRow("Порт:", self.port_edit)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        buttons.button(QDialogButtonBox.StandardButton.Ok).setText("Підключитися")
        buttons.button(QDialogButtonBox.StandardButton.Cancel).setText("Скасувати")
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        form.addRow(buttons)


class MainWindow(QMainWindow):
    # Сигнали для подій з мережевих потоків: Qt доставляє їх у потік інтерфейсу.
    remote_state = pyqtSignal(dict)       # новий стан від хоста (гість) або після ходу гостя (хост)
    guest_changed = pyqtSignal(bool, str)
    connection_lost = pyqtSignal()

    def __init__(self, adapter: EngineAdapter):
        super().__init__()
        self.setWindowTitle("Казкові шахи")
        self.resize(1000, 700)
        self._engine = adapter            # локальний рушій (є завжди; у режимі гостя не використовується)
        self._adapter = adapter           # через що йдуть запити: локальний рушій або віддалений
        self._mode = "local"              # local | host | guest
        self._host: Optional[HostSession] = None
        self._remote: Optional[RemoteEngineAdapter] = None
        self._guest_online = False
        self.remote_state.connect(self._on_remote_state)
        self.guest_changed.connect(self._on_guest_changed)
        self.connection_lost.connect(self._on_connection_lost)
        self._state: Optional[dict] = None
        self._draft_open = False
        self._init_ui()
        self._init_menu()
        self._update_mode_label()
        self._start_engine()

    # ------------------------------------------------------------ UI

    def _init_ui(self) -> None:
        central = QWidget()
        self.setCentralWidget(central)
        layout = QHBoxLayout(central)

        self.board_widget = ChessBoardWidget(PIECES_DIR)
        self.board_widget.move_requested.connect(self._on_move_requested)
        self.board_widget.selection_changed.connect(self._on_selection_changed)
        layout.addWidget(self.board_widget, stretch=3)

        side = QVBoxLayout()
        self.mode_label = QLabel()
        side.addWidget(self.mode_label)

        self.new_game_btn = QPushButton("Нова гра")
        self.new_game_btn.clicked.connect(self._on_new_game)
        side.addWidget(self.new_game_btn)

        self.status_label = QLabel()
        status_font = QFont(self.font())
        status_font.setPointSize(status_font.pointSize() + 3)
        status_font.setBold(True)
        self.status_label.setFont(status_font)
        self.status_label.setWordWrap(True)
        side.addWidget(self.status_label)

        turn_buttons = QHBoxLayout()
        self.skip_btn = QPushButton("Пропустити додатковий хід")
        self.skip_btn.setToolTip("Завершити хід, не використовуючи решту додаткових ходів")
        self.skip_btn.clicked.connect(self._on_skip)
        self.draft_btn = QPushButton("Обрати баф...")
        self.draft_btn.clicked.connect(self._open_draft)
        turn_buttons.addWidget(self.skip_btn)
        turn_buttons.addWidget(self.draft_btn)
        side.addLayout(turn_buttons)

        side.addWidget(QLabel("Історія ходів:"))
        self.history_list = QListWidget()
        mono = QFont("Consolas")
        mono.setStyleHint(QFont.StyleHint.Monospace)
        self.history_list.setFont(mono)
        side.addWidget(self.history_list, stretch=2)

        buttons = QHBoxLayout()
        self.undo_btn = QPushButton("Скасувати")
        self.redo_btn = QPushButton("Повернути")
        self.undo_btn.clicked.connect(self._on_undo)
        self.redo_btn.clicked.connect(self._on_redo)
        buttons.addWidget(self.undo_btn)
        buttons.addWidget(self.redo_btn)
        side.addLayout(buttons)

        self.material_label = QLabel()
        self.captured_white_label = QLabel()
        self.captured_black_label = QLabel()
        glyph_font = QFont(self.font())
        glyph_font.setPointSize(glyph_font.pointSize() + 4)
        for label in (self.captured_white_label, self.captured_black_label):
            label.setFont(glyph_font)
            label.setWordWrap(True)
        side.addWidget(self.material_label)
        side.addWidget(self.captured_white_label)
        side.addWidget(self.captured_black_label)

        side.addWidget(QLabel("Вибрана фігура:"))
        # Scrollable, so long buff descriptions (queen!) are never cut off.
        self.piece_info = QTextBrowser()
        self.piece_info.setOpenLinks(False)
        self.piece_info.setMinimumHeight(120)
        self.piece_info.setPlainText("Натисніть на будь-яку фігуру, щоб її оглянути.")
        side.addWidget(self.piece_info, stretch=3)

        layout.addLayout(side, stretch=1)
        self._set_controls_enabled(False)

    def _init_menu(self) -> None:
        game = self.menuBar().addMenu("Гра")
        local = QAction("Локальна гра (двоє за одним ПК)", self)
        local.triggered.connect(self._switch_to_local)
        game.addAction(local)
        host = QAction("Створити мережеву гру (я — білі)...", self)
        host.triggered.connect(self._start_hosting)
        game.addAction(host)
        join = QAction("Підключитися до гри (я — чорні)...", self)
        join.triggered.connect(self._join_game)
        game.addAction(join)

        self.debug_menu = self.menuBar().addMenu("Налагодження")
        grant = QAction("Дати баф вибраній фігурі...", self)
        grant.setShortcut("Ctrl+B")
        grant.triggered.connect(self._on_debug_grant)
        self.debug_menu.addAction(grant)
        dice = QAction("Задати кубики ферзя (d12)...", self)
        dice.setShortcut("Ctrl+D")
        dice.triggered.connect(self._on_debug_dice)
        self.debug_menu.addAction(dice)

    # ------------------------------------------------------------ чия черга

    def _my_color(self) -> Optional[str]:
        return {"host": HOST_ROLE, "guest": GUEST_ROLE}.get(self._mode)

    def _is_my_turn(self) -> bool:
        mine = self._my_color()
        if mine is None:
            return True
        if self._mode == "host" and not self._guest_online:
            return False
        return bool(self._state) and active_color(self._state) == mine

    def _set_controls_enabled(self, enabled: bool) -> None:
        remote = self._mode != "local"
        mine = enabled and self._is_my_turn()
        can_undo = enabled and not remote and bool(self._state and self._state.get("can_undo"))
        can_redo = enabled and not remote and bool(self._state and self._state.get("can_redo"))
        self.undo_btn.setEnabled(can_undo)
        self.redo_btn.setEnabled(can_redo)
        self.new_game_btn.setEnabled(enabled and self._mode != "guest")
        phase = self._state.get("phase") if self._state else None
        self.skip_btn.setEnabled(mine and bool(self._state and self._state.get("can_skip")))
        self.draft_btn.setEnabled(mine and phase == "draft")
        self.board_widget.set_interactive(mine)
        if hasattr(self, "debug_menu"):
            self.debug_menu.setEnabled(not remote)
        self.board_widget.set_flipped(self._mode == "guest")

    # ------------------------------------------------------------ engine communication

    def _start_engine(self) -> None:
        try:
            self._engine.start()
            self._apply(self._engine.send({"cmd": "new_game"}))
        except EngineError as exc:
            self._engine_unavailable(str(exc))

    def _send(self, payload: dict) -> dict:
        """Одна команда рушію: напряму (локально), через HostSession (хост) або через TCP (гість)."""
        if self._mode == "host" and self._host is not None:
            return self._host.execute(HOST_ROLE, payload)
        return self._adapter.send(payload)

    def _request(self, payload: dict) -> bool:
        """Швидкий синхронний запит (хід, скасування...). True, якщо рушій його прийняв."""
        try:
            response = self._send(payload)
        except EngineError as exc:
            self._engine_failed(str(exc))
            return False
        if response.get("status") != "ok":
            self.statusBar().showMessage(i18n.engine_message(response.get("message", "Помилка рушія")), 4000)
            return False
        self._apply(response)
        return True

    def _engine_failed(self, message: str) -> None:
        if self._mode == "guest":
            self._on_connection_lost()
            return
        QMessageBox.critical(self, "Помилка рушія",
                             f"{message}\n\nРушій буде перезапущено з новою грою.")
        try:
            self._engine.restart()
            self._apply(self._engine.send({"cmd": "new_game"}))
        except EngineError as exc:
            self._engine_unavailable(str(exc))

    def _engine_unavailable(self, message: str) -> None:
        self._state = None
        self._set_controls_enabled(False)
        self.status_label.setText("Рушій недоступний")
        QMessageBox.critical(self, "Помилка рушія", message)

    # ------------------------------------------------------------ віддалений режим

    def _update_mode_label(self) -> None:
        texts = {
            "local": "Режим: двоє гравців за одним ПК",
            "host": "Режим: мережева гра — ви хост, граєте білими",
            "guest": "Режим: мережева гра — ви гість, граєте чорними",
        }
        self.mode_label.setText(texts[self._mode])

    def _stop_network(self) -> None:
        if self._host is not None:
            self._host.stop()
            self._host = None
        if self._remote is not None:
            self._remote.stop()
            self._remote = None
        self._guest_online = False

    def _switch_to_local(self) -> None:
        if self._mode == "local":
            return
        self._stop_network()
        self._mode = "local"
        self._adapter = self._engine
        self._update_mode_label()
        self._request({"cmd": "new_game"})

    def _start_hosting(self) -> None:
        self._stop_network()
        if not self._engine.is_running():
            self._start_engine()
        host = HostSession(self._engine, DEFAULT_PORT,
                           on_remote_state=self.remote_state.emit,
                           on_guest_changed=self.guest_changed.emit)
        try:
            host.start()
        except EngineError as exc:
            QMessageBox.critical(self, "Мережева гра", str(exc))
            return
        self._host, self._mode, self._adapter = host, "host", self._engine
        self._update_mode_label()
        self._request({"cmd": "new_game"})
        addresses = "\n".join(f"   {ip}:{host.port}" for ip in local_addresses())
        QMessageBox.information(
            self, "Мережева гра",
            "Гру створено, ви граєте білими.\n\nСкажіть другові одну з адрес (у «Гра → Підключитися»):\n"
            f"{addresses}\n\nУ різних мережах потрібен VPN-застосунок (Radmin VPN, ZeroTier) "
            "або відкритий порт у брандмауері Windows.")

    def _join_game(self) -> None:
        dialog = ConnectDialog(self)
        if dialog.exec() != QDialog.DialogCode.Accepted:
            return
        self._stop_network()
        remote = RemoteEngineAdapter(dialog.host_edit.text().strip(), dialog.port_edit.value(),
                                     on_push=self.remote_state.emit,
                                     on_closed=self.connection_lost.emit)
        try:
            remote.start()
            state = remote.send({"cmd": "state"})
        except EngineError as exc:
            remote.stop()
            QMessageBox.critical(self, "Підключення", str(exc))
            return
        self._remote, self._adapter, self._mode = remote, remote, "guest"
        self._update_mode_label()
        self._apply(state)

    def _on_remote_state(self, state: dict) -> None:
        self._apply(state)

    def _on_guest_changed(self, connected: bool, who: str) -> None:
        if self._mode != "host":
            return
        self._guest_online = connected
        self.statusBar().showMessage(
            f"Гість підключився ({who})" if connected else "Гість відключився — чекаємо на повторне підключення", 6000)
        if self._state:
            self._apply(self._state)

    def _on_connection_lost(self) -> None:
        if self._mode != "guest":
            return
        self._stop_network()
        self._mode, self._adapter = "local", self._engine
        self._update_mode_label()
        QMessageBox.warning(self, "Мережева гра", "З'єднання з хостом втрачено. Повертаємося до локальної гри.")
        self._request({"cmd": "new_game"})

    # ------------------------------------------------------------ state -> widgets

    def _apply(self, state: dict) -> None:
        self._state = state
        self.board_widget.set_state(state)
        self._update_history(state.get("history", []))
        self.status_label.setText(self._status_text(state))

        material = state.get("material", {})
        self.material_label.setText(
            f"Матеріал: білі {material.get('white', 0)}  ·  чорні {material.get('black', 0)}")
        captured = state.get("captured", {})
        self.captured_white_label.setText(
            "Білі побили: " + " ".join(GLYPHS.get(c, c) for c in captured.get("white", [])))
        self.captured_black_label.setText(
            "Чорні побили: " + " ".join(GLYPHS.get(c, c) for c in captured.get("black", [])))

        self._set_controls_enabled(True)
        draft = state.get("draft")
        if (state.get("phase") == "draft" and not self._draft_open
                and (self._my_color() is None or (draft and draft.get("color") == self._my_color()))):
            QTimer.singleShot(0, self._open_draft)  # після перемальовування дошки

    def _status_text(self, state: dict) -> str:
        turn_color = state.get("turn", "white")
        side = i18n.color_gen(turn_color)
        winner = i18n.color("black" if turn_color == "white" else "white")
        phase = state.get("phase")
        dice = state.get("dice") or []
        dice_text = ("   d12: " + " + ".join(str(d) for d in dice)) if dice else ""
        note = ""
        if self._mode == "host" and not self._guest_online:
            note = "\n⏳ Чекаємо, поки гість підключиться"
        elif self._mode != "local" and not self._is_my_turn() and state.get("state") in ("playing", "check"):
            note = "\n⏳ Хід суперника"
        if phase == "draft" and state.get("draft"):
            draft = state["draft"]
            who = i18n.color(draft["color"])
            return f"{who}: {i18n.piece(draft['name']).lower()} — оберіть баф{note}"
        if phase == "extra" and state.get("extra"):
            left = state["extra"].get("left", 1)
            check = " — шах!" if state.get("state") == "check" else ""
            return f"Хід {side}: додатковий хід (лишилось {left}) або «Пропустити»{check}{dice_text}{note}"
        status = state.get("state", "")
        if status == "checkmate":
            return f"Мат! Перемогли {winner.lower()} ({state.get('result', '')})"
        if status in i18n.STATUS:
            text = i18n.STATUS[status].format(side=side)
            return text + (dice_text + note if status in ("playing", "check") else "")
        return status

    def _update_history(self, san: list) -> None:
        self.history_list.clear()
        for i in range(0, len(san), 2):
            black = san[i + 1] if i + 1 < len(san) else ""
            self.history_list.addItem(f"{i // 2 + 1:>3}. {san[i]:<16}{black}")
        self.history_list.scrollToBottom()

    def _on_selection_changed(self, piece: Optional[dict]) -> None:
        if piece is None:
            self.piece_info.setPlainText("Натисніть на будь-яку фігуру, щоб її оглянути.")
            return
        # The dice shown are this turn's roll of the side to move (the bot's roll is seen after its move).
        dice = self._state.get("dice", []) if self._state and piece.get("color") == self._state.get("turn") else []
        self.piece_info.setHtml(self._piece_html(piece, dice))

    @staticmethod
    def _piece_html(piece: dict, dice: Optional[list] = None) -> str:
        """Вибрана фігура: назва, вартість, прогрес, бафи (з описом), пул, ефекти d12 ферзя."""
        e = escape
        color = i18n.color(piece["color"])
        if piece.get("phantom"):
            return (f"<b>{color}: фантом</b><br>Утримує шах свого слона й блокує лінії до кінця "
                    "наступного ходу. Взяття фантома прибирає й слона.")
        name = i18n.piece("Ghost pawn" if piece.get("ghost") else piece["name"])
        parts = [f"<b style='font-size:11pt'>{color}: {e(name.lower())}</b>",
                 f"Вартість: {piece['value']} &nbsp;·&nbsp; Зроблено ходів: {piece['moves']}"]

        progress = piece.get("progress", {})
        if progress.get("moves_need"):
            unit = "взяття" if progress.get("per_capture") else "бали"
            parts.append(f"Наступний баф: ходи {progress['moves']}/{progress['moves_need']} &nbsp;·&nbsp; "
                         f"{unit} {progress['captures']}/{progress['captures_need']}")

        buffs = piece.get("buffs", [])
        pool = piece.get("pool", [])
        parts.append("Бафи: " + (", ".join(e(i18n.buff_name(b)) for b in buffs) if buffs else "немає"))
        parts.append("Пул: " + (", ".join(e(i18n.buff_name(b)) for b in pool) if pool else "порожній"))
        for i, b in enumerate(buffs, 1):
            parts.append(f"<b>{i}. {e(i18n.buff_name(b))}</b><br>"
                         f"<span style='color:#444'>{e(i18n.buff_desc(b))}</span>")

        if piece.get("ghost"):
            parts.append("<i>Тура проходить крізь цього пішака.</i>")

        effects = piece.get("effects_info", [])
        if piece.get("effects") or effects:
            rolled = dice or piece.get("effects", [])
            parts.append("<b>d12 цього ходу:</b> " + (" + ".join(str(n) for n in rolled) if rolled else "—"))
            if effects:
                rows = []
                for eff in effects:
                    tag = " <i>(запам'ятовано)</i>" if eff.get("remembered") else ""
                    rows.append(f"<b>{eff['n']}</b>{tag}: {e(i18n.d12_text(eff['n'], eff['text']))}")
                parts.append("<b>Що зараз може ферзь:</b><br>" + "<br>".join(rows))
        if piece.get("resurrect"):
            parts.append(f"Повертається, якщо його поб'ють ({piece['resurrect']}×).")

        path = piece.get("path", [])
        shown = (["…"] + path[-8:]) if len(path) > 8 else path
        parts.append("<span style='color:#666'>Шлях: " + " → ".join(shown) + "</span>")
        return "<br>".join(parts[:3]) + "".join(f"<p style='margin:4px 0'>{p}</p>" for p in parts[3:])

    def _on_move_requested(self, from_sq: int, to_sq: int) -> None:
        if not self._state:
            return
        candidates = [m for m in self._state.get("legal_moves", [])
                      if m["from"] == from_sq and m["to"] == to_sq]
        if not candidates:
            return
        chosen = candidates[0]
        if len(candidates) > 1:
            only_promotions = all(m.get("option", 0) == 0 and m["promo"] for m in candidates)
            if only_promotions:
                promo = PromotionDialog.ask(self._state["turn"], PIECES_DIR, self)
                chosen = next((m for m in candidates if m["promo"] == promo), None)
            else:
                chosen = MoveOptionDialog.ask(candidates, self)
            if chosen is None:
                return  # dialog closed - move cancelled
        self._request({"cmd": "move", "from": from_sq, "to": to_sq,
                       "promo": chosen["promo"], "option": chosen.get("option", 0)})

    def _on_skip(self) -> None:
        self._request({"cmd": "skip"})

    def _open_draft(self) -> None:
        if not self._state or self._state.get("phase") != "draft" or self._draft_open:
            return
        self._draft_open = True
        try:
            buff = BuffDraftDialog.ask(self._state["draft"], PIECES_DIR, self)
        finally:
            self._draft_open = False
        if buff:
            self._request({"cmd": "pick_buff", "buff": buff})
        else:
            self.statusBar().showMessage("Оберіть баф, щоб продовжити (кнопка «Обрати баф...»).", 5000)

    def _on_debug_dice(self) -> None:
        text, ok = QInputDialog.getText(
            self, "Кубики ферзя (налагодження)",
            "d12 на цей хід (одне або два числа 1–12, напр. \"4\" або \"10 2\"):")
        if not ok:
            return
        try:
            values = [int(v) for v in text.replace(",", " ").split()]
        except ValueError:
            values = []
        if not 1 <= len(values) <= 2:
            QMessageBox.warning(self, "Кубики ферзя", "Введіть одне або два числа від 1 до 12.")
            return
        first = values[0]
        second = values[1] if len(values) == 2 else (2 if first == 1 else 1)
        self._request({"cmd": "debug_dice", "d1": first, "d2": second})

    def _on_debug_grant(self) -> None:
        square = self.board_widget.selected_square()
        piece = self.board_widget.piece_at(square)
        if piece is None:
            QMessageBox.information(self, "Дати баф", "Спершу виберіть фігуру на дошці.")
            return
        pool = piece.get("pool", [])
        if not pool:
            QMessageBox.information(self, "Дати баф", f"У пулі цієї фігури ({i18n.piece(piece['name']).lower()}) не лишилось бафів.")
            return
        names = [i18n.buff_name(b) for b in pool]
        name, ok = QInputDialog.getItem(self, "Дати баф (налагодження)", f"Баф для фігури «{i18n.piece(piece['name']).lower()}»:", names, 0, False)
        if ok and name:
            buff = pool[names.index(name)]["id"]
            self._request({"cmd": "debug_grant", "square": square, "buff": buff})

    def _on_new_game(self) -> None:
        self._request({"cmd": "new_game"})

    def _on_undo(self) -> None:
        self._request({"cmd": "undo"})

    def _on_redo(self) -> None:
        self._request({"cmd": "redo"})

    def closeEvent(self, event) -> None:
        self._stop_network()
        self._engine.stop()
        super().closeEvent(event)


def main() -> int:
    app = QApplication(sys.argv)
    window = MainWindow(EngineAdapter())
    window.showMaximized()   # the board + panel never get cut off on small / scaled screens
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
