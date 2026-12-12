#pragma once
// Concrete buffs (README, "Система бафів"). Each movement buff = Buff (what the player picks
// in the Buff Draft) + its BuffDecorator (how it changes the piece's moves).

#include "Buff.h"

// ================================================================ Pawn

class AlekhinesGunMovement final : public BuffDecorator {
public:
    using BuffDecorator::BuffDecorator;
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override;
    Bitboard attacks(const Board& board, const Piece& self, int from) const override;
};

class AlekhinesGun final : public Buff {
public:
    AlekhinesGun();
    std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const override;
};

class BongcloudMovement final : public BuffDecorator {
public:
    using BuffDecorator::BuffDecorator;
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override;
    Bitboard attacks(const Board& board, const Piece& self, int from) const override;
};

class Bongcloud final : public Buff {
public:
    Bongcloud();
    std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const override;
};

// Layer 1: turns every capture of the lower layers into two variants (move / stay).
class GladMovement final : public BuffDecorator {
public:
    using BuffDecorator::BuffDecorator;
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override;
};

class GladIDidntOvercommit final : public Buff {
public:
    GladIDidntOvercommit();
    std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const override;
};

// ================================================================ Bishop

class BishopMoving final : public Buff {
public:
    BishopMoving();
    void onMove(const MoveEvent& event, TurnEffects& effects) const override;
};

class SetupBishop final : public Buff {
public:
    SetupBishop();
    void onMove(const MoveEvent& event, TurnEffects& effects) const override;
};

class CoverMyAnglesMovement final : public BuffDecorator {
public:
    using BuffDecorator::BuffDecorator;
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override;
    Bitboard attacks(const Board& board, const Piece& self, int from) const override;
};

class CoverMyAngles final : public Buff {
public:
    CoverMyAngles();
    std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const override;
};

// ================================================================ Knight

// Layer 1: every knight jump gets its two possible paths (long leg first / short leg first).
// A second variant is only added when the paths give different results.
class KnightPathMovement final : public BuffDecorator {
public:
    KnightPathMovement(std::shared_ptr<const Movement> inner, bool destroys)
        : BuffDecorator(std::move(inner)), destroys_(destroys) {}
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override;

private:
    bool destroys_;  // "I like to wait...": enemy pieces on the path are removed
};

class KingsideKnight final : public Buff {
public:
    KingsideKnight();
    std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const override;
    void onMove(const MoveEvent& event, TurnEffects& effects) const override;
};

class EveryoneDeservesProtection final : public Buff {
public:
    EveryoneDeservesProtection();
    bool resurrects() const override { return true; }
};

class WaitForMistake final : public Buff {
public:
    WaitForMistake();
    std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const override;
    void onMove(const MoveEvent& event, TurnEffects& effects) const override;
};

// ================================================================ Rook

class QueenAlmostReady final : public Buff {
public:
    QueenAlmostReady();
    void onGained(int ownerId, const Buff& gained, GainEffects& effects) const override;
};

// The rook (or the queen it became) slides through its own ghost pawns.
class GhostPassMovement final : public BuffDecorator {
public:
    using BuffDecorator::BuffDecorator;
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override;
    Bitboard attacks(const Board& board, const Piece& self, int from) const override;
};

class TheyWontExpectThis final : public Buff {
public:
    TheyWontExpectThis();
    std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const override;
    void onGained(int ownerId, const Buff& gained, GainEffects& effects) const override;
};

// The teleport itself is a free action offered by the Game (it depends on the turn, not on the piece).
class SendinCastle final : public Buff {
public:
    SendinCastle();
};

// ================================================================ Queen

class DevelopQueen final : public Buff {   // free teleport: offered by the Game
public:
    DevelopQueen();
};

// Layer 1: adds the moves of this turn's d12 effects and, under effect 3, removes the captures.
class QueenEffectsMovement final : public BuffDecorator {
public:
    using BuffDecorator::BuffDecorator;
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override;
    Bitboard attacks(const Board& board, const Piece& self, int from) const override;
};

class ReadyToPromoteQueen final : public Buff {
public:
    ReadyToPromoteQueen();
    std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const override;
    void onMove(const MoveEvent& event, TurnEffects& effects) const override;
};

class CheckmateBuff final : public Buff {   // doubles the queen's rolls: handled by the Game
public:
    CheckmateBuff();
};

// ================================================================ King

class RookSwapMovement final : public BuffDecorator {
public:
    using BuffDecorator::BuffDecorator;
    void generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const override;
};

class TheyAlmostHadMe final : public Buff {
public:
    TheyAlmostHadMe();
    std::shared_ptr<const Movement> decorate(std::shared_ptr<const Movement> inner) const override;
};

// The rule lives in Board::inCheck(): the enemy king's attack does not count against this king.
class AlmostHadEm final : public Buff {
public:
    AlmostHadEm();
};

class ICanImprove final : public Buff {
public:
    ICanImprove();
    void onMove(const MoveEvent& event, TurnEffects& effects) const override;
};

// Queen d12 effects (README, table "Ефекти d12").
namespace D12 {
    bool knightMoves(const Piece& queen);    // 1, 6
    bool capturesBanned(const Piece& queen); // 3 without the cure 1/6
    int jumps(const Piece& queen);           // 7, 9: how many pieces may be jumped over
    std::string describe(int effect);        // text for the GUI
}
