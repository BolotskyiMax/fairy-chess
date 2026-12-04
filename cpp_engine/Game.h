#pragma once
// Game = board + rules of the match (status, notation, repetition, buffs, turn phases) + Undo/Redo.
//
// Undo/Redo uses Command (every player action is a GameAction) + Memento (a full snapshot of the
// game taken before and after the action).
// A turn goes through phases (State pattern): normal move -> extra moves -> Buff Draft -> ...
// Each phase decides which actions are allowed; the Game does the actual work.

#include "Board.h"

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

enum class GameStatus { Playing, Check, Checkmate, Stalemate, DrawRepetition, DrawFiftyMoves };

const char* statusName(GameStatus status);

class Game;

// A piece that has earned a buff and waits for its owner to pick one (Buff Draft).
struct DraftRequest {
    int pieceId;
    bool byCaptures;   // false = by moves
};

// Random numbers of one turn, rolled in advance (the bot may know them before the turn).
struct RollSet {
    int d12[2] = {1, 1};      // queen "Ready to promote queen" (the 2nd die only with "Checkmate")
    int square[2] = {0, 0};   // Develop Queen: where the search for the teleport square starts
};

// Everything about the match that is not on the board (stored in the Memento too).
struct TurnState {
    std::deque<int> extraQueue;           // extra moves left in this turn; value = max distance (0 = any)
    int extraPieceId = 0;                 // the piece that makes them
    std::set<std::string> usedTriggers;   // "pieceId:buffId" - each trigger works once per turn
    int phantomFrom = Square::None;       // Setup Bishop: square the check came from
    int phantomBishopId = 0;
    std::deque<DraftRequest> drafts;
    bool skipNext[2] = {false, false};    // resurrection without a free square of its path

    int teleportsUsed = 0;                // Develop Queen teleports used this turn
    bool kingTeleportUsed = false;        // d12 effect 12 used this turn
    bool sanOpened = false;               // this turn already has an entry in the move history

    std::set<int> fullyBuffed[2];         // pieces that have ever had 3 buffs at once
    RollSet rolls[2];                     // rolls of the current/last turn of each side
    RollSet nextRolls[2];                 // rolls of each side's next turn
};

// ---------------------------------------------------------------- State

class TurnPhase {
public:
    virtual ~TurnPhase() = default;
    virtual const char* name() const = 0;   // "move", "extra", "draft", "over" (sent to the GUI)
    virtual std::vector<Move> legalMoves(const Game& game) const = 0;
    virtual bool canSkip() const { return false; }

    // Actions; the default answer is "not now" (std::runtime_error).
    virtual void play(Game& game, const Move& move) const;
    virtual void skip(Game& game) const;
    virtual void pickBuff(Game& game, const std::string& buffId) const;
};

class MovePhase final : public TurnPhase {
public:
    const char* name() const override { return "move"; }
    std::vector<Move> legalMoves(const Game& game) const override;
    void play(Game& game, const Move& move) const override;
};

class ExtraMovePhase final : public TurnPhase {
public:
    const char* name() const override { return "extra"; }
    std::vector<Move> legalMoves(const Game& game) const override;
    bool canSkip() const override { return true; }
    void play(Game& game, const Move& move) const override;
    void skip(Game& game) const override;
};

class DraftPhase final : public TurnPhase {
public:
    const char* name() const override { return "draft"; }
    std::vector<Move> legalMoves(const Game&) const override { return {}; }
    void pickBuff(Game& game, const std::string& buffId) const override;
};

class GameOverPhase final : public TurnPhase {
public:
    const char* name() const override { return "over"; }
    std::vector<Move> legalMoves(const Game&) const override { return {}; }
};

// ---------------------------------------------------------------- Memento

// Opaque snapshot. Only Game can read or create it.
class GameMemento {
    friend class Game;

private:
    GameMemento() = default;

    std::unique_ptr<Board> board_;
    std::vector<Move> moves_;
    std::vector<std::string> san_;
    std::vector<std::string> captured_[2];
    std::map<std::string, int> repetitions_;
    TurnState turn_;
    const TurnPhase* phase_ = nullptr;
    GameStatus status_ = GameStatus::Playing;
    std::mt19937 rng_;
    std::vector<std::unique_ptr<Piece>> limbo_;
};

// ---------------------------------------------------------------- Command

class GameCommand {
public:
    virtual ~GameCommand() = default;
    virtual void execute(Game& game) = 0;
    virtual void undo(Game& game) = 0;
};

// One player action (move, extra move, skip, buff pick...). The first execute() runs it;
// redo restores the "after" snapshot, so random effects will repeat exactly.
class GameAction final : public GameCommand {
public:
    explicit GameAction(std::function<void(Game&)> perform) : perform_(std::move(perform)) {}
    void execute(Game& game) override;
    void undo(Game& game) override;

private:
    std::function<void(Game&)> perform_;
    std::unique_ptr<GameMemento> before_;
    std::unique_ptr<GameMemento> after_;
};

class CommandHistory {
public:
    void execute(std::unique_ptr<GameCommand> command, Game& game);
    bool undo(Game& game);
    bool redo(Game& game);
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    void clear();

private:
    std::vector<std::unique_ptr<GameCommand>> undo_;
    std::vector<std::unique_ptr<GameCommand>> redo_;
};

// ---------------------------------------------------------------- Game

class Game {
public:
    explicit Game(std::shared_ptr<const PieceFactory> factory);

    void newGame();
    void loadFen(const std::string& fen);
    void setSeed(unsigned seed);   // tests: makes the dice repeatable (call before newGame/loadFen)

    // Player actions. They return false and fill `error` if the action is not allowed now.
    bool tryMove(int from, int to, char promotion, int option, std::string& error);
    bool tryMove(int from, int to, char promotion, std::string& error) { return tryMove(from, to, promotion, OptionNormal, error); }
    bool trySkip(std::string& error);                                    // skip the remaining extra moves
    bool tryPickBuff(const std::string& buffId, std::string& error);     // Buff Draft
    bool tryGrantBuff(int square, const std::string& buffId, std::string& error);  // debug / demo
    bool trySetDice(int first, int second, std::string& error);                    // debug / demo: this turn's d12
    void playMove(const Move& move);   // the move must be legal

    bool undo() { return history_.undo(*this); }
    bool redo() { return history_.redo(*this); }
    bool canUndo() const { return history_.canUndo(); }
    bool canRedo() const { return history_.canRedo(); }

    const Board& board() const { return *board_; }
    GameStatus status() const { return status_; }
    bool isOver() const;
    std::string result() const;        // "1-0", "0-1", "1/2-1/2" or "" while playing
    const std::vector<Move>& legalMoves() const { return legal_; }
    const std::vector<Move>& moves() const { return moves_; }
    const std::vector<std::string>& sanHistory() const { return san_; }
    const std::vector<std::string>& capturedBy(Color c) const { return captured_[colorIndex(c)]; }

    const TurnPhase& phase() const { return *phase_; }
    const TurnState& turnState() const { return turn_; }
    int extraMoveSquare() const;       // square of the piece making extra moves, or Square::None
    int extraLeft() const { return static_cast<int>(turn_.extraQueue.size()); }
    std::vector<int> queenDice(Color side) const;   // d12 rolled for this side's current turn (empty without the buff)
    const DraftRequest* currentDraft() const { return turn_.drafts.empty() ? nullptr : &turn_.drafts.front(); }

    // Originator API for the Memento/Command classes.
    std::unique_ptr<GameMemento> saveState() const;
    void restoreState(const GameMemento& memento);

    // Called by the phases (State) - not by the GUI.
    std::vector<Move> normalMoves() const;   // board moves + free teleports
    std::vector<Move> extraMoves() const;
    void playNormalMove(const Move& move);
    void playExtraMove(const Move& move);
    void skipExtraMoves();
    void pickBuff(const std::string& buffId);

private:
    class Effects;      // TurnEffects implementation handed to the buffs
    class GainHandler;  // GainEffects implementation

    void resetHistory();
    std::vector<Move> freeActions() const;
    void executeFree(const Move& move);
    void giveBuff(int square, const std::string& buffId);
    void spawnPawn(int nearSquare, Color color, int ghostOf, int count);
    void afterTeleport(int pieceId);
    void rollTurn(Color side);
    void applyQueenDice(Color side);
    void applyDiceTo(int square);
    void returnFromLimbo(Color side);
    RollSet roll();
    void addSan(const std::string& san, bool continuesTurn);
    void act(std::function<void(Game&)> action);
    void executeMove(const Move& move, bool extra);
    void resurrect(std::unique_ptr<Piece> piece);
    void continueTurn();
    void finishTurn();
    void startTurn();
    void resolvePhase();
    void computeLegal();
    std::string sanWithoutSuffix(const Move& move) const;
    Bitboard checkers(const Board& board, Color by) const;

    std::shared_ptr<const PieceFactory> factory_;
    std::unique_ptr<Board> board_;
    std::vector<Move> legal_;
    GameStatus status_ = GameStatus::Playing;
    std::vector<Move> moves_;
    std::vector<std::string> san_;
    std::vector<std::string> captured_[2];
    std::map<std::string, int> repetitions_;
    TurnState turn_;
    const TurnPhase* phase_;
    CommandHistory history_;
    std::mt19937 rng_;
    std::vector<std::unique_ptr<Piece>> limbo_;   // queens that come back next turn (d12 effect 8)
};
