#include "EngineServer.h"

#include "Buffs.h"

#include <algorithm>

#include <cctype>
#include <iostream>
#include <sstream>
#include <stdexcept>

// ---------------------------------------------------------------- StateSerializer

std::string StateSerializer::buffJson(const Buff& buff) {
    return "{\"id\":" + jsonQuote(buff.id()) + ",\"name\":" + jsonQuote(buff.name()) +
           ",\"desc\":" + jsonQuote(buff.description()) + "}";
}

std::string StateSerializer::pieceJson(const Piece& piece) {
    std::ostringstream o;
    o << "{\"code\":" << jsonQuote(piece.code())
      << ",\"id\":" << piece.id()
      << ",\"name\":" << jsonQuote(piece.name())
      << ",\"color\":" << jsonQuote(colorName(piece.color()))
      << ",\"value\":" << piece.value()
      << ",\"moves\":" << piece.moveCount()
      << ",\"path\":[";
    const auto& path = piece.pathHistory();
    for (size_t i = 0; i < path.size(); ++i) {
        if (i) o << ',';
        o << jsonQuote(Square::name(path[i]));
    }
    o << "],\"buffs\":[";
    for (size_t i = 0; i < piece.buffs().size(); ++i) {
        if (i) o << ',';
        o << buffJson(*piece.buffs()[i]);
    }
    o << "],\"pool\":[";
    for (size_t i = 0; i < piece.pool().size(); ++i) {
        if (i) o << ',';
        o << buffJson(*piece.pool()[i]);
    }
    const BuffRule rule = piece.buffRule();
    o << "],\"progress\":{\"moves\":" << piece.buffMoves() << ",\"moves_need\":" << rule.movesNeeded
      << ",\"captures\":" << piece.captureProgress() << ",\"captures_need\":" << rule.capturesNeeded
      << ",\"per_capture\":" << (rule.perCapture ? "true" : "false") << "}"
      << ",\"phantom\":" << (piece.isPhantom() ? "true" : "false")
      << ",\"ghost\":" << (piece.ghostOf() != 0 ? "true" : "false") << ",\"effects\":[";
    for (size_t i = 0; i < piece.rolledEffects().size(); ++i) o << (i ? "," : "") << piece.rolledEffects()[i];
    o << "],\"remembered\":[";
    for (size_t i = 0; i < piece.rememberedEffects().size(); ++i) o << (i ? "," : "") << piece.rememberedEffects()[i];
    o << "],\"effects_info\":[";   // every active effect (rolled now or remembered) with its text
    bool first = true;
    for (int e = 1; e <= 12; ++e) {
        if (!piece.hasEffect(e)) continue;
        const auto& rem = piece.rememberedEffects();
        const bool remembered = std::find(rem.begin(), rem.end(), e) != rem.end();
        o << (first ? "" : ",") << "{\"n\":" << e << ",\"text\":" << jsonQuote(D12::describe(e))
          << ",\"remembered\":" << (remembered ? "true" : "false") << '}';
        first = false;
    }
    o << "],\"resurrect\":" << piece.resurrectCharges() << '}';
    return o.str();
}

// Text the GUI shows when several moves go to the same square (e.g. "Capture and stay").
std::string StateSerializer::moveLabel(const Move& move, const Board& board) {
    static const char* const kPromo[] = {"Queen", "Rook", "Bishop", "Knight"};
    std::string label;
    switch (move.option) {
        case OptionDevelopTeleport: return "Teleport to " + Square::name(move.to) + " (Develop Queen, free)";
        case OptionCastleTeleport: return "Teleport to " + Square::name(move.to) + " (Sendin' castle, free, once)";
        case OptionKingTeleport: return "Teleport to " + Square::name(move.to) + " next to the king (d12: 12, free)";
        case OptionAnyTeleport: return "Teleport to " + Square::name(move.to) + " (d12: 3, ends the turn)";
        case OptionRookSwap: return "Swap with the rook on " + Square::name(move.to);
        default: break;
    }
    if (move.swapWith != Square::None) return "Swap with the pawn on " + Square::name(move.to);
    if (move.stay) label = "Capture " + Square::name(move.captureSquare) + " and stay";
    else if (move.isCapture()) label = "Capture " + Square::name(move.captureSquare);
    else label = "Move to " + Square::name(move.to);

    if (move.via1 != Square::None) {
        label += " via " + Square::name(move.via1) + ", " + Square::name(move.via2);
        std::string destroyed;
        for (int sq : {move.via1, move.via2}) {
            if (move.destroy & Square::bit(sq)) destroyed += (destroyed.empty() ? "" : ", ") + Square::name(sq);
        }
        if (!destroyed.empty()) label += " (destroys " + destroyed + ")";
        else if (move.jumpedOver) label += " (jumps over a piece)";
    }
    if (move.promotion != 0) {
        const std::string order = "QRBN";
        const size_t i = order.find(move.promotion);
        label += ", promote to " + std::string(i < 4 ? kPromo[i] : "?");
    }
    (void)board;
    return label;
}

std::string StateSerializer::moveJson(const Move& move, const Board* board) {
    std::ostringstream o;
    o << "{\"from\":" << move.from << ",\"to\":" << move.to << ",\"promo\":"
      << jsonQuote(move.promotion ? std::string(1, move.promotion) : "")
      << ",\"option\":" << move.option;
    if (board != nullptr) o << ",\"label\":" << jsonQuote(moveLabel(move, *board));
    o << '}';
    return o.str();
}

std::string StateSerializer::serialize(const Game& game, const std::string& extra) {
    const Board& board = game.board();
    const Color turn = board.sideToMove();
    std::ostringstream o;

    o << "{\"status\":\"ok\""
      << ",\"state\":" << jsonQuote(statusName(game.status()))
      << ",\"result\":" << jsonQuote(game.result())
      << ",\"turn\":" << jsonQuote(colorName(turn))
      << ",\"fullmove\":" << board.fullmoveNumber()
      << ",\"check_square\":" << (board.inCheck(turn) ? board.kingSquare(turn) : Square::None);

    o << ",\"board\":[";
    for (int sq = 0; sq < 64; ++sq) {
        if (sq) o << ',';
        const Piece* piece = board.pieceAt(sq);
        o << (piece ? pieceJson(*piece) : "null");
    }
    o << ']';

    o << ",\"legal_moves\":[";
    const auto& legal = game.legalMoves();
    for (size_t i = 0; i < legal.size(); ++i) {
        if (i) o << ',';
        o << moveJson(legal[i], &board);
    }
    o << ']';

    // d12 of the queen of the side to move (shown after the opponent's move, README).
    const std::vector<int> dice = game.queenDice(board.sideToMove());
    o << ",\"dice\":[";
    for (size_t i = 0; i < dice.size(); ++i) o << (i ? "," : "") << dice[i];
    o << ']';

    // Turn phase (State): "move", "extra", "draft" or "over".
    o << ",\"phase\":" << jsonQuote(game.phase().name())
      << ",\"can_skip\":" << (game.phase().canSkip() ? "true" : "false")
      << ",\"extra\":";
    const int extraSq = game.extraMoveSquare();
    if (extraSq == Square::None) o << "null";
    else o << "{\"square\":" << extraSq << ",\"left\":" << game.extraLeft() << '}';

    o << ",\"draft\":";
    const DraftRequest* draft = game.currentDraft();
    const int draftSq = draft ? board.squareOf(draft->pieceId) : Square::None;
    if (draftSq == Square::None) {
        o << "null";
    } else {
        const Piece& p = *board.pieceAt(draftSq);
        o << "{\"square\":" << draftSq << ",\"name\":" << jsonQuote(p.name())
          << ",\"color\":" << jsonQuote(colorName(p.color()))
          << ",\"reason\":" << jsonQuote(draft->byCaptures ? "captures" : "moves") << ",\"options\":[";
        for (size_t i = 0; i < p.pool().size(); ++i) {
            if (i) o << ',';
            o << buffJson(*p.pool()[i]);
        }
        o << "]}";
    }

    o << ",\"history\":[";
    const auto& san = game.sanHistory();
    for (size_t i = 0; i < san.size(); ++i) {
        if (i) o << ',';
        o << jsonQuote(san[i]);
    }
    o << ']';

    o << ",\"last_move\":" << (game.moves().empty() ? "null" : moveJson(game.moves().back()));

    o << ",\"captured\":{";
    for (Color c : {Color::White, Color::Black}) {
        if (c == Color::Black) o << ',';
        o << jsonQuote(colorName(c)) << ":[";
        const auto& list = game.capturedBy(c);
        for (size_t i = 0; i < list.size(); ++i) {
            if (i) o << ',';
            o << jsonQuote(list[i]);
        }
        o << ']';
    }
    o << '}';

    o << ",\"material\":{\"white\":" << board.material(Color::White)
      << ",\"black\":" << board.material(Color::Black) << '}';
    o << ",\"can_undo\":" << (game.canUndo() ? "true" : "false")
      << ",\"can_redo\":" << (game.canRedo() ? "true" : "false");

    if (!extra.empty()) o << ',' << extra;
    o << '}';
    return o.str();
}

std::string StateSerializer::error(const std::string& message) {
    return "{\"status\":\"error\",\"message\":" + jsonQuote(message) + "}";
}

// ---------------------------------------------------------------- EngineServer

EngineServer::EngineServer(std::istream& in, std::ostream& out, std::shared_ptr<const PieceFactory> factory)
    : in_(in), out_(out), game_(std::move(factory)) {
    registerDefaultHandlers();
}

void EngineServer::registerHandler(const std::string& command, Handler handler) {
    handlers_[command] = std::move(handler);
}

void EngineServer::registerDefaultHandlers() {
    registerHandler("state", [this](const JsonObject&) {
        return StateSerializer::serialize(game_);
    });
    registerHandler("new_game", [this](const JsonObject&) {
        game_.newGame();
        return StateSerializer::serialize(game_);
    });
    registerHandler("load_fen", [this](const JsonObject& r) {
        game_.loadFen(r.getString("fen"));
        return StateSerializer::serialize(game_);
    });
    registerHandler("move", [this](const JsonObject& r) { return onMove(r); });
    registerHandler("undo", [this](const JsonObject&) {
        return game_.undo() ? StateSerializer::serialize(game_) : StateSerializer::error("Nothing to undo");
    });
    registerHandler("redo", [this](const JsonObject&) {
        return game_.redo() ? StateSerializer::serialize(game_) : StateSerializer::error("Nothing to redo");
    });
    registerHandler("skip", [this](const JsonObject&) {
        std::string error;
        const bool ok = game_.trySkip(error);
        return onAction(ok, error);
    });
    registerHandler("pick_buff", [this](const JsonObject& r) {
        std::string error;
        const bool ok = game_.tryPickBuff(r.getString("buff"), error);
        return onAction(ok, error);
    });
    // Debug / demo: give a buff from the piece's pool right away.
    registerHandler("debug_grant", [this](const JsonObject& r) {
        std::string error;
        const bool ok = game_.tryGrantBuff(static_cast<int>(r.getInt("square", -1)), r.getString("buff"), error);
        return onAction(ok, error);
    });
    registerHandler("debug_dice", [this](const JsonObject& r) {
        std::string error;
        const int first = static_cast<int>(r.getInt("d1", 1));
        const bool ok = game_.trySetDice(first, static_cast<int>(r.getInt("d2", first == 1 ? 2 : 1)), error);
        return onAction(ok, error);
    });
    registerHandler("quit", [this](const JsonObject&) {
        running_ = false;
        return std::string("{\"status\":\"ok\",\"state\":\"quit\"}");
    });
}

std::string EngineServer::onMove(const JsonObject& request) {
    const long long from = request.getInt("from", -1);
    const long long to = request.getInt("to", -1);
    if (from < 0 || from > 63 || to < 0 || to > 63) {
        return StateSerializer::error("'from' and 'to' must be squares 0..63");
    }
    const std::string promo = request.getString("promo");
    const char promotion = promo.empty() ? 0 : static_cast<char>(std::toupper(static_cast<unsigned char>(promo[0])));

    const int option = static_cast<int>(request.getInt("option", OptionNormal));

    std::string error;
    const bool ok = game_.tryMove(static_cast<int>(from), static_cast<int>(to), promotion, option, error);
    return onAction(ok, error);
}

std::string EngineServer::onAction(bool ok, const std::string& error) {
    return ok ? StateSerializer::serialize(game_) : StateSerializer::error(error);
}

std::string EngineServer::handle(const std::string& line) {
    try {
        const JsonObject request = JsonObject::parse(line);
        const std::string command = request.getString("cmd");
        const auto it = handlers_.find(command);
        if (it == handlers_.end()) return StateSerializer::error("Unknown command: '" + command + "'");
        return it->second(request);
    } catch (const std::exception& e) {
        return StateSerializer::error(e.what());
    }
}

void EngineServer::run() {
    std::string line;
    while (running_ && std::getline(in_, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        out_ << handle(line) << std::endl;  // std::endl flushes - Python waits for this line
    }
}
