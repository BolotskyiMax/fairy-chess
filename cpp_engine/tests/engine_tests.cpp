// Engine self-tests. Build and run with:  run.bat test
// Perft counts the number of positions reachable in N moves and compares them with
// well-known reference values - any bug in move generation changes these numbers.

#include "../EngineServer.h"
#include "../Game.h"

#include <cctype>
#include <iostream>
#include <sstream>
#include <string>

namespace {
    int failures = 0;

    void check(bool condition, const std::string& name) {
        std::cout << (condition ? "[PASS] " : "[FAIL] ") << name << '\n';
        if (!condition) ++failures;
    }

    long long perft(const Board& board, int depth) {
        if (depth == 0) return 1;
        long long nodes = 0;
        for (const Move& move : board.legalMoves()) {
            Board child(board);
            child.applyMove(move);
            nodes += perft(child, depth - 1);
        }
        return nodes;
    }

    // Plays moves given as "e2e4", "e7e8q", ...
    bool play(Game& game, const std::string& moves) {
        std::istringstream in(moves);
        std::string m;
        while (in >> m) {
            const int from = Square::parse(m.substr(0, 2));
            const int to = Square::parse(m.substr(2, 2));
            const char promo = m.size() > 4 ? static_cast<char>(std::toupper(m[4])) : 0;
            std::string error;
            if (!game.tryMove(from, to, promo, error)) {
                std::cout << "       move " << m << " rejected: " << error << '\n';
                return false;
            }
        }
        return true;
    }

    int sq(const char* name) { return Square::parse(name); }

    bool grant(Game& game, const char* square, const char* buff) {
        std::string error;
        if (game.tryGrantBuff(sq(square), buff, error)) return true;
        std::cout << "       grant " << buff << " on " << square << " failed: " << error << '\n';
        return false;
    }

    bool hasMove(const Game& game, const char* from, const char* to, int option = OptionNormal) {
        for (const Move& m : game.legalMoves()) {
            if (m.from == sq(from) && m.to == sq(to) && m.option == option) return true;
        }
        return false;
    }

    bool move(Game& game, const char* from, const char* to, int option = OptionNormal, char promo = 0) {
        std::string error;
        if (game.tryMove(sq(from), sq(to), promo, option, error)) return true;
        std::cout << "       move " << from << to << " rejected: " << error << '\n';
        return false;
    }

    std::string phase(const Game& game) { return game.phase().name(); }
    const Piece* at(const Game& game, const char* square) { return game.board().pieceAt(sq(square)); }
}

void buffTests(const std::shared_ptr<PieceFactory>& factory);

int main() {
    auto factory = PieceFactory::createStandard();

    // --- Perft (reference values from the Chess Programming Wiki)
    struct PerftCase { const char* name; const char* fen; int depth; long long expected; };
    const PerftCase cases[] = {
        {"start position", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 3, 8902},
        {"kiwipete (castling, en passant)", "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 2, 2039},
        {"position 3 (pins, en passant)", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 4, 43238},
        {"position 4 (promotions)", "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 3, 9467},
        {"position 5", "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 3, 62379},
    };
    for (const auto& c : cases) {
        Board board(factory);
        board.loadFen(c.fen);
        const long long nodes = perft(board, c.depth);
        check(nodes == c.expected, std::string("perft ") + c.name + " = " + std::to_string(nodes));
    }

    // --- Game rules
    {
        Game game(factory);
        play(game, "f2f3 e7e5 g2g4 d8h4");
        check(game.status() == GameStatus::Checkmate && game.result() == "0-1", "fool's mate is checkmate");
        check(game.sanHistory().back() == "Qh4#", "mate is written as Qh4#");
    }
    {
        Game game(factory);
        game.loadFen("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1");
        check(game.status() == GameStatus::Stalemate, "stalemate detected");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/5r2/R3K2R w KQ - 0 1");
        std::string error;
        check(!game.tryMove(60, 62, 0, error), "cannot castle through an attacked square");
        check(game.tryMove(60, 58, 0, error) && game.sanHistory().back() == "O-O-O", "queen-side castling works");
        check(game.board().pieceAt(59) && game.board().pieceAt(59)->symbol() == 'R', "rook moved to d1");
    }
    {
        Game game(factory);
        play(game, "e2e4 a7a6 e4e5 d7d5");
        std::string error;
        check(game.tryMove(Square::parse("e5"), Square::parse("d6"), 0, error), "en passant is legal");
        check(game.board().isEmpty(Square::parse("d5")), "en passant removes the pawn");
        check(game.sanHistory().back() == "exd6", "en passant notation exd6");
    }
    {
        Game game(factory);
        game.loadFen("8/P6k/8/8/8/8/8/K7 w - - 0 1");
        check(play(game, "a7a8n"), "under-promotion to knight");
        check(game.board().pieceAt(0)->symbol() == 'N' && game.sanHistory().back() == "a8=N", "promoted piece is a knight");
    }
    {
        Game game(factory);
        play(game, "g1f3 g8f6 f3g1 f6g8 g1f3 g8f6 f3g1 f6g8");
        check(game.status() == GameStatus::DrawRepetition, "threefold repetition");
    }
    {
        Game game(factory);
        play(game, "e2e4 e7e5 g1f3");
        const std::string afterThree = game.board().positionKey();
        check(game.undo() && game.undo() && game.sanHistory().size() == 1, "undo twice");
        check(game.redo() && game.redo() && game.board().positionKey() == afterThree, "redo restores the position");
        play(game, "b8c6");
        check(!game.canRedo(), "a new move clears the redo stack");
        check(game.board().pieceAt(Square::parse("f3"))->moveCount() == 1, "piece move counter survives undo/redo");
    }

    // --- Protocol
    {
        std::istringstream in;
        std::ostringstream out;
        EngineServer server(in, out, factory);
        check(server.handle("{\"cmd\":\"new_game\"}").find("\"status\":\"ok\"") != std::string::npos, "protocol: new_game");
        check(server.handle("{\"cmd\":\"move\",\"from\":52,\"to\":36}").find("\"history\":[\"e4\"]") != std::string::npos, "protocol: move e2-e4");
        check(server.handle("{\"cmd\":\"move\",\"from\":52,\"to\":28}").find("Illegal move") != std::string::npos, "protocol: illegal move rejected");
        check(server.handle("not json").find("\"status\":\"error\"") != std::string::npos, "protocol: bad JSON gives an error");
        check(server.handle("{\"cmd\":\"fly\"}").find("Unknown command") != std::string::npos, "protocol: unknown command");
    }

    buffTests(factory);

    std::cout << (failures == 0 ? "\nAll tests passed.\n" : "\nSome tests FAILED.\n");
    return failures == 0 ? 0 : 1;
}

// ================================================================ buffs

void buffTests(const std::shared_ptr<PieceFactory>& factory) {
    std::cout << "\n--- buffs\n";
    std::string error;

    // --- pools and counters
    {
        Game game(factory);
        check(at(game, "g1")->pool().size() == 3 && at(game, "e2")->pool().size() == 3, "knight and pawn start with 3 buffs in the pool");
        check(at(game, "a1")->pool().size() == 3 && at(game, "d1")->pool().size() == 3 && at(game, "e1")->pool().size() == 3, "rook, queen and king pools are full");
        play(game, "g1f3 a7a6 f3d4 b7b6 d4f5 c7c6 f5g3 d7d6");
        check(at(game, "g3")->buffMoves() == 4 && phase(game) == "move", "4 knight moves - no buff yet");
        check(move(game, "g3", "e4") && phase(game) == "draft", "5th knight move -> Buff Draft at the end of the turn");
        check(game.currentDraft() && game.currentDraft()->pieceId == at(game, "e4")->id() && !game.currentDraft()->byCaptures,
              "the draft belongs to the knight, reason: moves");
        check(!game.tryMove(sq("e7"), sq("e5"), 0, error), "no moves while a buff must be picked");
        check(!game.tryPickBuff(BuffIds::Bongcloud, error), "a buff from another pool cannot be picked");
        check(game.tryPickBuff(BuffIds::KingsideKnight, error), "pick Kingside Knight");
        const Piece* knight = at(game, "e4");
        check(knight->hasBuff(BuffIds::KingsideKnight) && knight->pool().size() == 2 && knight->buffMoves() == 0,
              "buff owned, left the pool, move counter spent");
        check(phase(game) == "move" && game.board().sideToMove() == Color::Black, "then Black moves");
        check(game.undo() && phase(game) == "draft" && !at(game, "e4")->hasBuff(BuffIds::KingsideKnight), "undo returns to the draft");
        check(game.redo() && at(game, "e4")->hasBuff(BuffIds::KingsideKnight), "redo picks the buff again");
    }
    {
        // Points: the knight takes a pawn (1) - nothing; then a bishop (4) -> 5 >= 3: one buff, 2 carry over.
        Game game(factory);
        game.loadFen("4k3/8/3b4/8/8/2p5/8/1N2K3 w - - 0 1");
        play(game, "b1c3 d6e7");
        check(at(game, "c3")->captureProgress() == 1 && phase(game) == "move", "1 point - no buff yet");
        play(game, "c3b5 e7d6 b5d6");
        check(phase(game) == "move" && game.board().sideToMove() == Color::Black, "a capture buff waits for the owner's next turn");
        play(game, "e8d8");
        check(phase(game) == "draft" && game.currentDraft() && game.currentDraft()->byCaptures,
              "at the start of White's turn: Buff Draft by captures");
        game.tryPickBuff(BuffIds::WaitForMistake, error);
        check(at(game, "d6")->captureProgress() == 2, "extra points carry over (5 - 3 = 2)");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1");
        play(game, "e4d5 e8e7");
        check(phase(game) == "draft" && game.currentDraft()->pieceId == at(game, "d5")->id(), "pawn: every capture -> buff next turn");
    }

    // --- pawn
    {
        Game game(factory);
        game.loadFen("4k3/8/8/4p3/4P3/8/8/4K3 w - - 0 1");
        check(!hasMove(game, "e4", "e5"), "a normal pawn cannot take straight ahead");
        grant(game, "e4", BuffIds::AlekhinesGun);
        check(hasMove(game, "e4", "e5"), "Alekhine's Gun: takes straight ahead");
        game.loadFen("8/8/8/4k3/4P3/8/8/4K3 w - - 0 1");
        grant(game, "e4", BuffIds::AlekhinesGun);
        check(game.board().inCheck(Color::Black), "Alekhine's Gun pawn gives check straight ahead");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/3PP3/4K3 w - - 0 1");
        grant(game, "e2", BuffIds::Bongcloud);
        check(hasMove(game, "e2", "f3") && hasMove(game, "e2", "f2") && hasMove(game, "e2", "e4"), "Bongcloud: steps in any direction, double push from rank 2");
        check(!hasMove(game, "e2", "f1") && !hasMove(game, "e2", "d1"), "Bongcloud never steps back to rank 1");
        check(move(game, "e2", "d2") && at(game, "d2")->hasBuff(BuffIds::Bongcloud) && at(game, "e2")->symbol() == 'P',
              "swap with the neighbour pawn: they change places");
        game.loadFen("4k3/8/8/8/8/8/4Pp2/4K3 w - - 0 1");
        grant(game, "e2", BuffIds::Bongcloud);
        check(!hasMove(game, "e2", "f2"), "Bongcloud alone does not capture");
        grant(game, "e2", BuffIds::AlekhinesGun);
        check(hasMove(game, "e2", "f2"), "Bongcloud + Alekhine's Gun: captures sideways too");

        Game prom(factory);
        prom.loadFen("1k6/6P1/8/8/8/8/8/K7 w - - 0 1");
        grant(prom, "g7", BuffIds::Bongcloud);
        check(move(prom, "g7", "h8", OptionNormal, 'Q') && at(prom, "h8")->symbol() == 'Q', "Bongcloud: diagonal step to the last rank promotes");
        check(at(prom, "h8")->buffs().empty() && at(prom, "h8")->buffMoves() == 0, "the promoted piece is clean");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1");
        grant(game, "e4", BuffIds::GladIDidntOvercommit);
        check(hasMove(game, "e4", "d5", OptionNormal) && hasMove(game, "e4", "d5", OptionStay), "Glad I didn't overcommit: capture with a choice");
        check(move(game, "e4", "d5", OptionStay) && at(game, "e4") && at(game, "e4")->symbol() == 'P' && game.board().isEmpty(sq("d5")),
              "stay: the pawn stays on e4, d5 is taken");
        check(at(game, "e4")->buffMoves() == 1, "capturing without moving still counts as a move");
    }

    // --- bishop
    {
        Game game(factory);
        game.loadFen("1k6/8/8/8/8/4p3/8/2B1K3 w - - 0 1");
        grant(game, "c1", BuffIds::BishopMoving);
        check(move(game, "c1", "e3") && phase(game) == "extra" && game.board().sideToMove() == Color::White,
              "Let's get that bishop moving: capture -> extra move");
        bool onlyBishop = !game.legalMoves().empty();
        for (const Move& m : game.legalMoves()) onlyBishop = onlyBishop && m.from == sq("e3");
        check(onlyBishop, "only the bishop makes the extra move");
        check(!hasMove(game, "e3", "f4") && hasMove(game, "e3", "d4"), "an extra move may not give check (Bf4+ is not allowed)");
        check(move(game, "e3", "d4") && phase(game) == "move" && game.board().sideToMove() == Color::Black,
              "after the extra move the turn passes");
        check(at(game, "d4")->buffMoves() == 1, "extra moves do not count towards buffs");
        check(game.sanHistory().back() == "Bxe3 Bd4", "the extra move is written after the main move");
        check(game.undo() && phase(game) == "extra" && game.undo() && phase(game) == "move" && at(game, "c1"), "undo steps back through the extra move");
    }
    {
        Game game(factory);
        game.loadFen("1k6/8/8/8/8/4p3/8/2B1K3 w - - 0 1");
        grant(game, "c1", BuffIds::BishopMoving);
        move(game, "c1", "e3");
        check(game.trySkip(error) && phase(game) == "move" && game.board().sideToMove() == Color::Black, "an extra move can be skipped");
        check(!game.trySkip(error), "nothing to skip in a normal turn");
    }
    {
        // Setup Bishop: check -> extra move, a phantom keeps the check.
        Game game(factory);
        game.loadFen("5k2/8/8/8/8/8/8/2B1K3 w - - 0 1");
        grant(game, "c1", BuffIds::SetupBishop);
        check(move(game, "c1", "h6") && phase(game) == "extra", "Setup Bishop: check -> extra move");
        check(!hasMove(game, "h6", "g7"), "the extra move may not give a new check (Bg7+)");
        check(move(game, "h6", "e3") && at(game, "h6") && at(game, "h6")->isPhantom(), "the bishop leaves, a phantom stays on h6");
        check(game.board().inCheck(Color::Black) && game.status() == GameStatus::Check, "the phantom keeps the check");
        check(game.board().material(Color::White) == 4, "the phantom is worth nothing");
        check(!hasMove(game, "f8", "g7"), "g7 is covered by the phantom");
        play(game, "f8e8");
        check(game.board().isEmpty(sq("h6")), "the phantom vanishes at the end of the opponent's turn");
    }
    {
        Game game(factory);
        game.loadFen("5k2/8/8/8/7r/8/8/2B1K3 w - - 0 1");
        grant(game, "c1", BuffIds::SetupBishop);
        move(game, "c1", "h6");
        move(game, "h6", "e3");
        check(move(game, "h4", "h6") && game.board().isEmpty(sq("e3")) && at(game, "h6")->symbol() == 'R',
              "Rxh6 takes the phantom - its bishop on e3 disappears too");
        check(at(game, "h6")->captureProgress() == 4 && game.capturedBy(Color::Black).size() == 1, "the capturer gets the bishop's points");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/3p4/3B4/8/8/4K3 w - - 0 1");
        check(!hasMove(game, "d4", "d5") && !hasMove(game, "d4", "e4"), "a normal bishop does not move straight");
        grant(game, "d4", BuffIds::CoverMyAngles);
        check(hasMove(game, "d4", "d5") && hasMove(game, "d4", "e4") && !hasMove(game, "d4", "d6"), "I'll cover my angles: 1 square straight, captures too");
    }

    // --- knight
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/3P4/3NK3 w - - 0 1");
        grant(game, "d1", BuffIds::KingsideKnight);
        check(move(game, "d1", "f2") && phase(game) == "extra", "Kingside Knight: jump over a piece -> extra move");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/8/N3K3 w - - 0 1");
        grant(game, "a1", BuffIds::KingsideKnight);
        check(move(game, "a1", "b3") && phase(game) == "move" && game.board().sideToMove() == Color::Black, "nothing on the path - no extra move");
    }
    {
        // b1-c3: long leg first = b2,b3 (pawn on b3); short leg first = c1,c2 (empty).
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/1p6/8/1N2K3 w - - 0 1");
        grant(game, "b1", BuffIds::KingsideKnight);
        check(hasMove(game, "b1", "c3", OptionNormal) && hasMove(game, "b1", "c3", OptionAltPath), "Kingside Knight: both paths offered when they differ");
        check(!hasMove(game, "b1", "d2", OptionAltPath), "only one variant when both paths are the same (b1-d2)");
        grant(game, "b1", BuffIds::WaitForMistake);
        int variants = 0;
        for (const Move& m : game.legalMoves()) variants += m.from == sq("b1") && m.to == sq("c3");
        check(variants == 2, "with both knight buffs the paths are not doubled");
        check(move(game, "b1", "c3", OptionNormal) && game.board().isEmpty(sq("b3")), "I like to wait...: the pawn on the path is destroyed");
        check(phase(game) == "extra" && game.extraLeft() == 2, "jump over + capture -> 2 extra moves (one per buff)");
        check(at(game, "c3")->captureProgress() == 1, "destroyed pieces give points");
        check(game.sanHistory().back() == "Nc3*", "notation marks destroyed pieces with *");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/1p6/8/1N2K3 w - - 0 1");
        grant(game, "b1", BuffIds::WaitForMistake);
        check(move(game, "b1", "c3", OptionAltPath) && !game.board().isEmpty(sq("b3")) && phase(game) == "move",
              "the other path leaves the pawn alone");
    }
    {
        Game game(factory);
        game.loadFen("8/8/8/8/8/1k6/8/1N2K3 w - - 0 1");
        grant(game, "b1", BuffIds::WaitForMistake);
        check(move(game, "b1", "c3", OptionNormal) && at(game, "b3") && at(game, "b3")->symbol() == 'K', "the king is never destroyed");
    }
    {
        // Resurrection: back to the last free square of its path.
        Game game(factory);
        game.loadFen("3rk3/8/8/8/8/8/8/4K1N1 w - - 0 1");
        grant(game, "g1", BuffIds::EveryoneDeservesProtection);
        play(game, "g1f3 e8f8 f3d4 f8g8 e1e2");
        check(move(game, "d8", "d4"), "Rxd4 takes the knight");
        const Piece* back = at(game, "f3");
        check(back && back->symbol() == 'N' && !back->hasBuff(BuffIds::EveryoneDeservesProtection),
              "the knight comes back to f3 (last free square of its path)");
        check(back && back->pool().size() == 3, "the buff is spent and back in the pool");
        check(game.capturedBy(Color::Black).empty(), "a resurrected knight is not listed as taken");
        check(at(game, "d4")->captureProgress() == 3, "the capturer still gets the points");
    }
    {
        // No free square on the path that does not give check -> any free square, the owner skips a turn.
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/8/rN2K3 w - - 0 1");
        grant(game, "b1", BuffIds::EveryoneDeservesProtection);
        play(game, "e1d2");
        check(move(game, "a1", "b1"), "Rxb1: b1 was the only square of its path, now taken");
        check(game.board().sideToMove() == Color::Black && game.sanHistory().back() == "--", "White skips the turn");
        int knights = 0;
        for (int i = 0; i < 64; ++i) knights += game.board().pieceAt(i) && game.board().pieceAt(i)->code() == "wN";
        check(knights == 1, "the knight is back on the board");
    }
    // --- rook
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/8/R3K3 w - - 0 1");
        grant(game, "a1", BuffIds::TheyWontExpectThis);
        const Piece* ghost = at(game, "a2");
        check(ghost && ghost->symbol() == 'P' && ghost->ghostOf() == at(game, "a1")->id(), "They won't expect this: a ghost pawn appears in front of the rook");
        check(hasMove(game, "a1", "a5") && hasMove(game, "a1", "a8"), "the rook moves through its ghost pawn");
        grant(game, "a1", BuffIds::SendinCastle);
        check(at(game, "b2") && at(game, "b2")->ghostOf() == at(game, "a1")->id(), "every later buff creates one more ghost (b2)");
        check(at(game, "a2")->pool().size() == 3, "a ghost pawn is a normal pawn with its own pool");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/8/R3K3 w - - 0 1");
        const int id = at(game, "a1")->id();
        grant(game, "a1", BuffIds::TheyWontExpectThis);
        grant(game, "a1", BuffIds::QueenAlmostReady);
        const Piece* q = at(game, "a1");
        check(q && q->symbol() == 'Q' && q->id() == id, "Queen almost ready: the rook becomes a queen (same piece)");
        check(q->hasBuff(BuffIds::TheyWontExpectThis) && !q->hasBuff(BuffIds::QueenAlmostReady), "it keeps its rook buffs");
        check(q->pool().size() == 3 && q->pool()[0]->id() == BuffIds::DevelopQueen, "its pool is now the queen's pool");
        check(game.board().material(Color::White) == 9 + 2, "queen (9) + two ghost pawns");
        check(hasMove(game, "a1", "a5") && hasMove(game, "a1", "c3"), "the new queen passes its ghosts in every direction (a2, b2)");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/8/4K2R w K - 0 1");
        grant(game, "h1", BuffIds::TheyWontExpectThis);
        check(at(game, "h2") && at(game, "h2")->ghostOf() != 0, "ghost on h2");
        check(move(game, "e1", "g1") && at(game, "f2") && at(game, "f2")->ghostOf() == at(game, "f1")->id(), "castling creates a ghost too (f2)");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/8/R5K1 w - - 0 1");
        grant(game, "a1", BuffIds::SendinCastle);
        check(hasMove(game, "a1", "f2", OptionCastleTeleport) && hasMove(game, "a1", "h2", OptionCastleTeleport), "Sendin' castle: teleport next to the king is offered");
        check(move(game, "a1", "f2", OptionCastleTeleport) && phase(game) == "move" && game.board().sideToMove() == Color::White,
              "the teleport does not use up the turn");
        const Piece* rook = at(game, "f2");
        check(rook && !rook->hasBuff(BuffIds::SendinCastle) && rook->pool().size() == 2 && rook->buffMoves() == 0,
              "one-time: the buff is gone (not back in the pool), the teleport is not counted");
        check(!hasMove(game, "f2", "g2", OptionCastleTeleport), "no second teleport");
        check(move(game, "f2", "f5") && game.board().sideToMove() == Color::Black && game.sanHistory().back() == "Ra1@f2 Rf5",
              "then the normal move; both in one history entry");
    }

    // --- king
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/8/R3K2R w - - 0 1");
        grant(game, "e1", BuffIds::TheyAlmostHadMe);
        check(hasMove(game, "e1", "h1", OptionRookSwap) && hasMove(game, "e1", "a1", OptionRookSwap), "They almost had me: swap with either rook");
        check(move(game, "e1", "h1", OptionRookSwap) && at(game, "h1")->symbol() == 'K' && at(game, "e1")->symbol() == 'R', "king and rook swap places");
        check(at(game, "h1")->buffMoves() == 1 && at(game, "e1")->buffMoves() == 1, "the swap counts as a move for both");
        play(game, "e8d8");
        check(!hasMove(game, "h1", "e1", OptionRookSwap) && hasMove(game, "h1", "a1", OptionRookSwap), "once per rook");
        game.loadFen("4k3/8/8/8/8/8/4r3/R3K3 w - - 0 1");
        grant(game, "e1", BuffIds::TheyAlmostHadMe);
        check(!hasMove(game, "e1", "a1", OptionRookSwap), "no swap while in check");
    }
    {
        Game game(factory);
        game.loadFen("8/8/8/3k4/8/3K4/8/8 w - - 0 1");
        check(!hasMove(game, "d3", "d4"), "kings may not stand next to each other");
        grant(game, "d3", BuffIds::AlmostHadEm);
        check(hasMove(game, "d3", "d4") && move(game, "d3", "d4") && game.board().inCheck(Color::Black), "Almost had 'em: the king steps next to the enemy king and gives check");
        check(!game.board().inCheck(Color::White), "the enemy king does not check it back");
        check(grant(game, "d5", BuffIds::AlmostHadEm) && !game.board().inCheck(Color::Black), "both kings with the buff: they simply stand side by side");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/8/1N2K3 w - - 0 1");
        grant(game, "b1", BuffIds::KingsideKnight);
        grant(game, "b1", BuffIds::EveryoneDeservesProtection);
        grant(game, "b1", BuffIds::WaitForMistake);
        check(game.turnState().fullyBuffed[0].size() == 1, "a piece with 3 buffs is remembered");
        grant(game, "e1", BuffIds::ICanImprove);
        check(move(game, "e1", "e2") && phase(game) == "extra" && game.extraLeft() == 1, "I can improve some abilities: +1 extra king move per such piece");
    }

    // --- queen
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/8/8/3QK3 w - - 0 1");
        grant(game, "d1", BuffIds::DevelopQueen);
        int teleports = 0, target = Square::None;
        for (const Move& m : game.legalMoves()) {
            if (m.option == OptionDevelopTeleport) { ++teleports; target = m.to; }
        }
        check(teleports == 1, "Develop Queen: exactly one (pre-rolled) teleport square");
        Bitboard attacked = at(game, "d1")->attacks(game.board(), sq("d1"));
        check(target != Square::None && (attacked & Square::bit(target)) && game.board().isEmpty(target), "the square is free and attacked by the queen");
        std::string err;
        check(game.tryMove(sq("d1"), target, 0, OptionDevelopTeleport, err) && phase(game) == "move" && game.board().sideToMove() == Color::White,
              "after the teleport the queen still has its move");
        check(game.board().pieceAt(target)->buffMoves() == 0, "the teleport is not counted");
        bool again = false;
        for (const Move& m : game.legalMoves()) again = again || m.option == OptionDevelopTeleport;
        check(!again, "only one teleport per turn");
        grant(game, Square::name(target).c_str(), BuffIds::Checkmate);
        again = false;
        for (const Move& m : game.legalMoves()) again = again || m.option == OptionDevelopTeleport;
        check(again, "with Checkmate: a second teleport");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/3p4/3Q4/8/4K3 w - - 0 1");
        game.trySetDice(1, 2, error);   // a known roll before the queen gets the dice buff
        grant(game, "d3", BuffIds::ReadyToPromoteQueen);
        game.trySetDice(2, 1, error);
        check(hasMove(game, "d3", "d4", OptionStay), "d12 = 2: capture a neighbour without moving");
        game.trySetDice(3, 1, error);
        check(!hasMove(game, "d3", "d4") && !hasMove(game, "d3", "d4", OptionStay) && hasMove(game, "d3", "h7", OptionAnyTeleport),
              "d12 = 3: no captures, teleport to any free square");
        game.trySetDice(1, 2, error);
        check(hasMove(game, "d3", "b4") && hasMove(game, "d3", "f2"), "d12 = 1: knight moves too");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/3P4/8/3Q4/8/4K3 w - - 0 1");
        game.trySetDice(1, 2, error);   // a known roll before the queen gets the dice buff
        grant(game, "d3", BuffIds::ReadyToPromoteQueen);
        game.trySetDice(1, 2, error);
        check(!hasMove(game, "d3", "d6"), "a normal queen stops at its own pawn");
        game.trySetDice(7, 1, error);
        check(hasMove(game, "d3", "d6") && hasMove(game, "d3", "d8"), "d12 = 7: jumps over one piece");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/3Q4/8/4K3 w - - 0 1");
        game.trySetDice(1, 2, error);   // a known roll before the queen gets the dice buff
        grant(game, "d3", BuffIds::ReadyToPromoteQueen);
        game.trySetDice(4, 1, error);
        check(move(game, "d3", "b5") && phase(game) == "extra", "d12 = 4: check by the queen gives an extra move");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/3p4/3Q4/8/4K3 w - - 0 1");
        game.trySetDice(1, 2, error);   // a known roll before the queen gets the dice buff
        grant(game, "d3", BuffIds::ReadyToPromoteQueen);
        game.trySetDice(5, 1, error);
        check(move(game, "d3", "d4") && phase(game) == "extra", "d12 = 5: a capture gives an extra move");
        check(hasMove(game, "d4", "a1") && !hasMove(game, "d4", "h8"), "... with half range (3 squares: a1 yes, h8 no)");
    }
    {
        Game game(factory);
        game.loadFen("3rk3/8/8/8/8/3Q4/8/4K3 w - - 0 1");
        game.trySetDice(1, 2, error);   // a known roll before the queen gets the dice buff
        grant(game, "d3", BuffIds::ReadyToPromoteQueen);
        game.trySetDice(8, 1, error);
        check(at(game, "d3")->resurrectCharges() == 1, "d12 = 8: the queen will come back once");
        play(game, "d3d5 d8d5");
        int queens = 0;
        for (int i = 0; i < 64; ++i) queens += game.board().pieceAt(i) && game.board().pieceAt(i)->code() == "wQ";
        check(queens == 1 && at(game, "d3") && at(game, "d3")->symbol() == 'Q', "at the start of White's turn the queen is back on d3");
        check(game.capturedBy(Color::Black).empty(), "it is not listed as taken");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/3Q4/8/4K3 w - - 0 1");
        game.trySetDice(1, 2, error);   // a known roll before the queen gets the dice buff
        grant(game, "d3", BuffIds::ReadyToPromoteQueen);
        game.trySetDice(11, 1, error);
        check(at(game, "d4") && at(game, "d4")->code() == "wP", "d12 = 11: a pawn appears next to the queen");
        game.trySetDice(12, 1, error);
        check(hasMove(game, "d3", "d2", OptionKingTeleport) && hasMove(game, "d3", "f2", OptionKingTeleport), "d12 = 12: free teleport next to the king");
    }
    {
        Game game(factory);
        game.loadFen("4k3/8/8/8/8/3Q4/8/4K3 w - - 0 1");
        game.trySetDice(1, 2, error);   // a known roll before the queen gets the dice buff
        grant(game, "d3", BuffIds::ReadyToPromoteQueen);
        game.trySetDice(1, 2, error);
        grant(game, "d3", BuffIds::Checkmate);
        game.trySetDice(10, 2, error);
        const Piece* q = at(game, "d3");
        check(q->rememberedEffects().size() == 1 && q->rememberedEffects()[0] == 2, "10 + 2 with Checkmate: effect 2 is remembered");
        game.trySetDice(10, 11, error);
        check(q->rememberedEffects().size() == 1, "11 paired with 10 is not remembered");
        for (int e : {1, 4, 5, 6, 7, 9, 12}) game.trySetDice(10, e, error);
        q = at(game, "d3");
        check(q->rememberedEffects().size() == 8, "all rememberable effects remembered");
        int before = 0, after = 0;
        for (int i = 0; i < 64; ++i) before += game.board().pieceAt(i) && game.board().pieceAt(i)->code() == "wP";
        game.trySetDice(3, 11, error);
        for (int i = 0; i < 64; ++i) after += game.board().pieceAt(i) && game.board().pieceAt(i)->code() == "wP";
        check(at(game, "d3")->hasEffect(3) && at(game, "d3")->rememberedEffects().size() == 9, "late game: effect 3 is remembered when it comes up");
        check(after - before == 2, "late game: effect 11 gives 2 pawns");
    }
    {
        // Rolls are made in advance and survive Undo/Redo.
        Game game(factory);
        game.setSeed(42);
        game.loadFen("4k3/8/8/8/8/3Q4/8/4K3 w - - 0 1");
        game.trySetDice(1, 2, error);   // a known roll before the queen gets the dice buff
        grant(game, "d3", BuffIds::ReadyToPromoteQueen);
        play(game, "e1e2");
        const int next = game.turnState().nextRolls[0].d12[0];
        play(game, "e8e7");
        check(game.queenDice(Color::White).size() == 1 && game.queenDice(Color::White)[0] == next, "White's d12 was known during Black's turn");
        const std::vector<int> dice = game.queenDice(Color::White);
        game.undo();
        game.redo();
        check(game.queenDice(Color::White) == dice, "undo/redo keeps the same roll");
    }

    {
        // Debug actions after the end of the game change nothing.
        Game game(factory);
        play(game, "f2f3 e7e5 g2g4 d8h4");
        check(game.status() == GameStatus::Checkmate, "fool's mate");
        check(!game.tryGrantBuff(sq("e1"), BuffIds::AlmostHadEm, error) && !game.trySetDice(2, 1, error) && game.isOver(),
              "no buffs or dice after checkmate - the game stays over");
    }
    {
        // Protocol
        std::istringstream in;
        std::ostringstream out;
        EngineServer server(in, out, factory);
        server.handle("{\"cmd\":\"load_fen\",\"fen\":\"1k6/8/8/8/8/4p3/8/2B1K3 w - - 0 1\"}");
        check(server.handle("{\"cmd\":\"debug_grant\",\"square\":58,\"buff\":\"bishop_moving\"}").find("Let's get that bishop moving") != std::string::npos,
              "protocol: debug_grant");
        const std::string s = server.handle("{\"cmd\":\"move\",\"from\":58,\"to\":44}");
        check(s.find("\"phase\":\"extra\"") != std::string::npos && s.find("\"can_skip\":true") != std::string::npos, "protocol: extra phase");
        check(server.handle("{\"cmd\":\"skip\"}").find("\"phase\":\"move\"") != std::string::npos, "protocol: skip");
        check(server.handle("{\"cmd\":\"pick_buff\",\"buff\":\"x\"}").find("\"status\":\"error\"") != std::string::npos, "protocol: pick_buff outside a draft is an error");
    }
}
