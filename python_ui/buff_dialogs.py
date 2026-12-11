"""Діалоги системи бафів: Buff Draft і вибір варіанта ходу."""
from __future__ import annotations

import os
from typing import Optional

from PyQt6.QtCore import QSize
from PyQt6.QtGui import QFont, QIcon
from PyQt6.QtWidgets import QCommandLinkButton, QDialog, QLabel, QPushButton, QVBoxLayout

import i18n


class BuffDraftDialog(QDialog):
    """Buff Draft: the player sees every buff left in the piece's pool and picks one."""

    def __init__(self, draft: dict, pieces_dir: str, parent=None):
        super().__init__(parent)
        self.setWindowTitle("Вибір бафа")
        self.choice: Optional[str] = None
        self.setMinimumWidth(460)

        layout = QVBoxLayout(self)
        color = draft.get("color", "white")
        reason = "за взяття" if draft.get("reason") == "captures" else "за ходи"
        title = QLabel(f"{i18n.color(color)}: {i18n.piece(draft.get('name', 'фігура')).lower()} отримує баф ({reason}). Оберіть один:")
        title_font = QFont(self.font())
        title_font.setBold(True)
        title.setFont(title_font)
        title.setWordWrap(True)
        layout.addWidget(title)

        code = ("w" if color == "white" else "b") + _letter(draft.get("name", ""))
        icon_path = os.path.join(pieces_dir, f"{code}.svg")
        for option in draft.get("options", []):
            # Command link button: bold title + wrapped description.
            button = QCommandLinkButton(i18n.buff_name(option), i18n.buff_desc(option))
            if os.path.exists(icon_path):
                button.setIcon(QIcon(icon_path))
                button.setIconSize(QSize(36, 36))
            button.clicked.connect(lambda _checked, buff=option["id"]: self._choose(buff))
            layout.addWidget(button)
        self.resize(560, self.sizeHint().height())

    def _choose(self, buff_id: str) -> None:
        self.choice = buff_id
        self.accept()

    @classmethod
    def ask(cls, draft: dict, pieces_dir: str, parent=None) -> Optional[str]:
        dialog = cls(draft, pieces_dir, parent)
        dialog.exec()
        return dialog.choice


class MoveOptionDialog(QDialog):
    """Several moves lead to the same square (capture and stay, which way the knight goes...)."""

    def __init__(self, moves: list, parent=None):
        super().__init__(parent)
        self.setWindowTitle("Оберіть хід")
        self.choice: Optional[dict] = None
        layout = QVBoxLayout(self)
        layout.addWidget(QLabel("Цей хід можна зробити кількома способами:"))
        for move in moves:
            button = QPushButton(i18n.move_label(move.get("label") or "Хід"))
            button.setStyleSheet("text-align: left; padding: 6px;")
            button.clicked.connect(lambda _checked, m=move: self._choose(m))
            layout.addWidget(button)

    def _choose(self, move: dict) -> None:
        self.choice = move
        self.accept()

    @classmethod
    def ask(cls, moves: list, parent=None) -> Optional[dict]:
        dialog = cls(moves, parent)
        dialog.exec()
        return dialog.choice


def _letter(name: str) -> str:
    return {"Pawn": "P", "Knight": "N", "Bishop": "B", "Rook": "R", "Queen": "Q", "King": "K"}.get(name, "P")
