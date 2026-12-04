"""Fairy Chess - PyQt6 GUI. All game rules live in the C++ engine; this file only shows them."""
from __future__ import annotations

import os
import sys
from typing import Optional

from PyQt6.QtCore import QTimer
from PyQt6.QtGui import QAction, QFont
from PyQt6.QtWidgets import (
    QApplication, QHBoxLayout, QInputDialog, QLabel, QListWidget, QMainWindow,
    QMessageBox, QPushButton, QTextBrowser, QVBoxLayout, QWidget,
)
from html import escape

from board_widget import ChessBoardWidget
from buff_dialogs import BuffDraftDialog, MoveOptionDialog
from engine_adapter import EngineAdapter, EngineError
from promotion_dialog import PromotionDialog

PIECES_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "Pieces")

GLYPHS = {
    "wK": "♔", "wQ": "♕", "wR": "♖", "wB": "♗", "wN": "♘", "wP": "♙",
    "bK": "♚", "bQ": "♛", "bR": "♜", "bB": "♝", "bN": "♞", "bP": "♟",
}


class MainWindow(QMainWindow):
    def __init__(self, adapter: EngineAdapter):
        super().__init__()
        self.setWindowTitle("Fairy Chess")
        self.resize(1000, 700)
        self._adapter = adapter
        self._state: Optional[dict] = None
        self._draft_open = False
        self._init_ui()
        self._init_menu()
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
        side.addWidget(QLabel("Mode: Player vs Player (Hotseat)"))

        self.new_game_btn = QPushButton("New Game")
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
        self.skip_btn = QPushButton("Skip extra move")
        self.skip_btn.setToolTip("End the turn without using the remaining extra moves")
        self.skip_btn.clicked.connect(self._on_skip)
        self.draft_btn = QPushButton("Choose buff...")
        self.draft_btn.clicked.connect(self._open_draft)
        turn_buttons.addWidget(self.skip_btn)
        turn_buttons.addWidget(self.draft_btn)
        side.addLayout(turn_buttons)

        side.addWidget(QLabel("Move History:"))
        self.history_list = QListWidget()
        mono = QFont("Consolas")
        mono.setStyleHint(QFont.StyleHint.Monospace)
        self.history_list.setFont(mono)
        side.addWidget(self.history_list, stretch=2)

        buttons = QHBoxLayout()
        self.undo_btn = QPushButton("Undo")
        self.redo_btn = QPushButton("Redo")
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

        side.addWidget(QLabel("Selected piece:"))
        # Scrollable, so long buff descriptions (queen!) are never cut off.
        self.piece_info = QTextBrowser()
        self.piece_info.setOpenLinks(False)
        self.piece_info.setMinimumHeight(120)
        self.piece_info.setPlainText("Click any piece to inspect it.")
        side.addWidget(self.piece_info, stretch=3)

        layout.addLayout(side, stretch=1)
        self._set_controls_enabled(False)

    def _init_menu(self) -> None:
        debug = self.menuBar().addMenu("Debug")
        grant = QAction("Give buff to selected piece...", self)
        grant.setShortcut("Ctrl+B")
        grant.triggered.connect(self._on_debug_grant)
        debug.addAction(grant)
        dice = QAction("Set queen dice (d12)...", self)
        dice.setShortcut("Ctrl+D")
        dice.triggered.connect(self._on_debug_dice)
        debug.addAction(dice)

    def _set_controls_enabled(self, enabled: bool) -> None:
        can_undo = enabled and bool(self._state and self._state.get("can_undo"))
        can_redo = enabled and bool(self._state and self._state.get("can_redo"))
        self.undo_btn.setEnabled(can_undo)
        self.redo_btn.setEnabled(can_redo)
        self.new_game_btn.setEnabled(enabled)
        phase = self._state.get("phase") if self._state else None
        self.skip_btn.setEnabled(enabled and bool(self._state and self._state.get("can_skip")))
        self.draft_btn.setEnabled(enabled and phase == "draft")
        self.board_widget.set_interactive(enabled)

    # ------------------------------------------------------------ engine communication

    def _start_engine(self) -> None:
        try:
            self._adapter.start()
            self._apply(self._adapter.send({"cmd": "new_game"}))
        except EngineError as exc:
            self._engine_unavailable(str(exc))

    def _request(self, payload: dict) -> bool:
        """Fast synchronous request (moves, undo...). Returns True if the engine accepted it."""
        try:
            response = self._adapter.send(payload)
        except EngineError as exc:
            self._engine_failed(str(exc))
            return False
        if response.get("status") != "ok":
            self.statusBar().showMessage(response.get("message", "Engine error"), 4000)
            return False
        self._apply(response)
        return True

    def _engine_failed(self, message: str) -> None:
        QMessageBox.critical(self, "Engine error",
                             f"{message}\n\nThe engine will be restarted with a new game.")
        try:
            self._adapter.restart()
            self._apply(self._adapter.send({"cmd": "new_game"}))
        except EngineError as exc:
            self._engine_unavailable(str(exc))

    def _engine_unavailable(self, message: str) -> None:
        self._state = None
        self._set_controls_enabled(False)
        self.status_label.setText("Engine unavailable")
        QMessageBox.critical(self, "Engine error", message)

    # ------------------------------------------------------------ state -> widgets

    def _apply(self, state: dict) -> None:
        self._state = state
        self.board_widget.set_state(state)
        self._update_history(state.get("history", []))
        self.status_label.setText(self._status_text(state))

        material = state.get("material", {})
        self.material_label.setText(
            f"Material: White {material.get('white', 0)}  ·  Black {material.get('black', 0)}")
        captured = state.get("captured", {})
        self.captured_white_label.setText(
            "White took: " + " ".join(GLYPHS.get(c, c) for c in captured.get("white", [])))
        self.captured_black_label.setText(
            "Black took: " + " ".join(GLYPHS.get(c, c) for c in captured.get("black", [])))

        self._set_controls_enabled(True)
        if state.get("phase") == "draft" and not self._draft_open:
            QTimer.singleShot(0, self._open_draft)  # after the board has been repainted

    @staticmethod
    def _status_text(state: dict) -> str:
        turn = state.get("turn", "white").capitalize()
        other = "Black" if turn == "White" else "White"
        phase = state.get("phase")
        dice = state.get("dice") or []
        dice_text = ("   d12: " + " + ".join(str(d) for d in dice)) if dice else ""
        if phase == "draft" and state.get("draft"):
            draft = state["draft"]
            return f"{draft['color'].capitalize()} {draft['name']}: pick a buff"
        if phase == "extra" and state.get("extra"):
            left = state["extra"].get("left", 1)
            check = " — Check!" if state.get("state") == "check" else ""
            return f"{turn}: extra move ({left} left) or Skip{check}{dice_text}"
        texts = {
            "playing": f"{turn} to move",
            "check": f"{turn} to move — Check!",
            "checkmate": f"Checkmate! {other} wins ({state.get('result', '')})",
            "stalemate": "Stalemate — draw",
            "draw_repetition": "Draw by threefold repetition",
            "draw_fifty_moves": "Draw by the fifty-move rule",
        }
        text = texts.get(state.get("state", ""), state.get("state", ""))
        return text + dice_text if state.get("state") in ("playing", "check") else text

    def _update_history(self, san: list) -> None:
        self.history_list.clear()
        for i in range(0, len(san), 2):
            black = san[i + 1] if i + 1 < len(san) else ""
            self.history_list.addItem(f"{i // 2 + 1:>3}. {san[i]:<16}{black}")
        self.history_list.scrollToBottom()

    def _on_selection_changed(self, piece: Optional[dict]) -> None:
        if piece is None:
            self.piece_info.setPlainText("Click any piece to inspect it.")
            return
        # The dice shown are this turn's roll of the side to move (the bot's roll is seen after its move).
        dice = self._state.get("dice", []) if self._state and piece.get("color") == self._state.get("turn") else []
        self.piece_info.setHtml(self._piece_html(piece, dice))

    @staticmethod
    def _piece_html(piece: dict, dice: Optional[list] = None) -> str:
        """Selected piece: name, value, progress, buffs (with what they do), pool, queen's d12 effects."""
        e = escape
        color = piece["color"].capitalize()
        if piece.get("phantom"):
            return (f"<b>{color} Phantom</b><br>Keeps the check of its bishop and blocks lines until the "
                    "end of the next turn. Capturing it removes the bishop too.")
        name = "Ghost pawn" if piece.get("ghost") else piece["name"]
        parts = [f"<b style='font-size:11pt'>{color} {e(name)}</b>",
                 f"Value: {piece['value']} &nbsp;·&nbsp; Moves made: {piece['moves']}"]

        progress = piece.get("progress", {})
        if progress.get("moves_need"):
            unit = "captures" if progress.get("per_capture") else "points"
            parts.append(f"Next buff: moves {progress['moves']}/{progress['moves_need']} &nbsp;·&nbsp; "
                         f"{unit} {progress['captures']}/{progress['captures_need']}")

        buffs = piece.get("buffs", [])
        pool = piece.get("pool", [])
        parts.append("Buffs: " + (", ".join(e(b["name"]) for b in buffs) if buffs else "none"))
        parts.append("Pool: " + (", ".join(e(b["name"]) for b in pool) if pool else "empty"))
        for i, b in enumerate(buffs, 1):
            parts.append(f"<b>{i}. {e(b['name'])}</b><br><span style='color:#444'>{e(b['desc'])}</span>")

        if piece.get("ghost"):
            parts.append("<i>Its rook moves through this pawn.</i>")

        effects = piece.get("effects_info", [])
        if piece.get("effects") or effects:
            rolled = dice or piece.get("effects", [])
            parts.append("<b>d12 this turn:</b> " + (" + ".join(str(n) for n in rolled) if rolled else "—"))
            if effects:
                rows = []
                for eff in effects:
                    tag = " <i>(remembered)</i>" if eff.get("remembered") else ""
                    rows.append(f"<b>{eff['n']}</b>{tag}: {e(eff['text'])}")
                parts.append("<b>What the queen can do now:</b><br>" + "<br>".join(rows))
        if piece.get("resurrect"):
            parts.append(f"Comes back if captured ({piece['resurrect']}×).")

        path = piece.get("path", [])
        shown = (["…"] + path[-8:]) if len(path) > 8 else path
        parts.append("<span style='color:#666'>Path: " + " → ".join(shown) + "</span>")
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
            self.statusBar().showMessage("Pick a buff to continue (button 'Choose buff...').", 5000)

    def _on_debug_dice(self) -> None:
        text, ok = QInputDialog.getText(
            self, "Set queen dice (debug)",
            "d12 for this turn (one or two numbers 1-12, e.g. \"4\" or \"10 2\"):")
        if not ok:
            return
        try:
            values = [int(v) for v in text.replace(",", " ").split()]
        except ValueError:
            values = []
        if not 1 <= len(values) <= 2:
            QMessageBox.warning(self, "Set queen dice", "Enter one or two numbers from 1 to 12.")
            return
        first = values[0]
        second = values[1] if len(values) == 2 else (2 if first == 1 else 1)
        self._request({"cmd": "debug_dice", "d1": first, "d2": second})

    def _on_debug_grant(self) -> None:
        square = self.board_widget.selected_square()
        piece = self.board_widget.piece_at(square)
        if piece is None:
            QMessageBox.information(self, "Give buff", "Select a piece on the board first.")
            return
        pool = piece.get("pool", [])
        if not pool:
            QMessageBox.information(self, "Give buff", f"The {piece['name']} has no buffs left in its pool.")
            return
        names = [b["name"] for b in pool]
        name, ok = QInputDialog.getItem(self, "Give buff (debug)", f"Buff for the {piece['name']}:", names, 0, False)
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
        self._adapter.stop()
        super().closeEvent(event)


def main() -> int:
    app = QApplication(sys.argv)
    window = MainWindow(EngineAdapter())
    window.showMaximized()   # the board + panel never get cut off on small / scaled screens
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
