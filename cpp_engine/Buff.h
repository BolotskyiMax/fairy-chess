#pragma once
// Buff system.
//
// Decorator: a piece's movement is a chain of Movement objects. The innermost one is
// BaseMovement (the piece's own chess rules); every buff that changes movement wraps the
// chain in one more BuffDecorator, which calls the inner layer and then adds or changes moves.
// The chain is immutable, so cloned pieces (Prototype) simply share it.
//
// Buffs that react to events (a capture, a check, being captured...) override the hooks
// of Buff; the Game calls them after every move.

#include "Types.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

class Board;
class Piece;

// ---------------------------------------------------------------- Decorator

class Movement {  // Component
public:
    virtual ~Movement() = default;
    virtual void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const = 0;
    virtual Bitboard attacks(const Board& board, const Piece& self, int from) const = 0;
};

class BaseMovement final : public Movement {  // Concrete component: plain chess rules
public:
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override;
    Bitboard attacks(const Board& board, const Piece& self, int from) const override;
};

class BuffDecorator : public Movement {  // Decorator: by default just forwards to the inner layer
public:
    explicit BuffDecorator(std::shared_ptr<const Movement> inner) : inner_(std::move(inner)) {}
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override {
        inner_->generate(board, self, from, out);
    }
    Bitboard attacks(const Board& board, const Piece& self, int from) const override {
        return inner_->attacks(board, self, from);
    }

protected:
    std::shared_ptr<const Movement> inner_;
};

// ---------------------------------------------------------------- events

// What happened in one move, as seen by the piece that made it.
struct MoveEvent {
    const Move& move;
    const Piece& piece;   // the moved piece, already on its new square
    int square;           // where it stands now
    int captures;         // real pieces removed by this move (phantoms do not count)
    bool gaveCheck;       // this piece attacks the enemy king from its new square
    bool extraMove;       // the move was an extra move
};

// What buffs may ask the Game to do after a move. Every trigger works once per turn (key = buff id).
class TurnEffects {
public:
    virtual ~TurnEffects() = default;
    // `range` > 0 limits how far the extra move may go (queen d12 effect 5: half range).
    virtual void grantExtraMove(const std::string& triggerKey, int range = 0) = 0;
    virtual void grantExtraMoves(const std::string& triggerKey, int count) = 0;
    virtual void leavePhantom(int square) = 0;   // Setup Bishop
    virtual int fullyBuffedPieces() const = 0;   // own pieces that have ever had 3 buffs at once
};

// What a buff may ask the Game to do when its owner gets a buff (this one or any later one).
class GainEffects {
public:
    virtual ~GainEffects() = default;
    virtual void spawnGhostPawn(int rookId) = 0;   // They won't expect this
    virtual void turnIntoQueen(int pieceId) = 0;   // Queen almost ready
};

// ---------------------------------------------------------------- Buff

class Buff {
public:
    // layer 0 = adds moves, layer 1 = changes the moves of the lower layers (applied last).
    Buff(std::string id, std::string name, std::string description, int layer = 0)
        : id_(std::move(id)), name_(std::move(name)), description_(std::move(description)), layer_(layer) {}
    virtual ~Buff() = default;

    const std::string& id() const { return id_; }
    const std::string& name() const { return name_; }
    const std::string& description() const { return description_; }
    int layer() const { return layer_; }

    // Decorator factory: wraps the movement chain. Buffs without movement changes return it as is.
    virtual std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const { return inner; }

    // Hook called after the owner of this buff moved.
    virtual void onMove(const MoveEvent&, TurnEffects&) const {}

    // Hook called when the owner gets a buff: `gained` is this buff itself or a later one.
    virtual void onGained(int ownerId, const Buff& gained, GainEffects& effects) const {
        (void)ownerId; (void)gained; (void)effects;
    }

    // Knight's "Everyone deserves protection": the piece comes back after being captured.
    virtual bool resurrects() const { return false; }

private:
    std::string id_;
    std::string name_;
    std::string description_;
    int layer_;
};

using BuffPtr = std::shared_ptr<const Buff>;

// Registry of all buffs and the 3-buff pool of every piece type (Singleton).
class BuffCatalog {
public:
    static const BuffCatalog& instance();

    BuffPtr find(const std::string& id) const;               // nullptr if unknown
    std::vector<BuffPtr> poolFor(char pieceSymbol) const;    // empty for types without buffs yet

private:
    BuffCatalog();
    void add(char pieceSymbol, BuffPtr buff);

    std::map<std::string, BuffPtr> byId_;
    std::map<char, std::vector<BuffPtr>> pools_;
};

// Buff ids (also used in the JSON protocol).
namespace BuffIds {
    constexpr const char* AlekhinesGun = "alekhines_gun";
    constexpr const char* GladIDidntOvercommit = "glad_overcommit";
    constexpr const char* Bongcloud = "bongcloud";
    constexpr const char* BishopMoving = "bishop_moving";
    constexpr const char* SetupBishop = "setup_bishop";
    constexpr const char* CoverMyAngles = "cover_angles";
    constexpr const char* KingsideKnight = "kingside_knight";
    constexpr const char* EveryoneDeservesProtection = "everyone_protection";
    constexpr const char* WaitForMistake = "wait_mistake";
    constexpr const char* QueenAlmostReady = "queen_almost_ready";
    constexpr const char* TheyWontExpectThis = "wont_expect_this";
    constexpr const char* SendinCastle = "sendin_castle";
    constexpr const char* DevelopQueen = "develop_queen";
    constexpr const char* ReadyToPromoteQueen = "ready_to_promote";
    constexpr const char* Checkmate = "checkmate";
    constexpr const char* TheyAlmostHadMe = "almost_had_me";
    constexpr const char* AlmostHadEm = "almost_had_em";
    constexpr const char* ICanImprove = "i_can_improve";
}

constexpr int kMaxGhostPawns = 5;

// Shared helper: adds `move` unless the very same move is already in `out` (from index `start`).
void addUniqueMove(std::vector<Move>& out, size_t start, const Move& move);
