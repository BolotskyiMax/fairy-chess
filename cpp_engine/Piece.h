#pragma once
// Movement is polymorphic: the board never asks "what type is this piece?".
// Buffs change it through a Decorator chain (see Buff.h): generateMoves()/attacks() go through
// the chain, and the innermost layer calls the piece's own baseMoves()/baseAttacks().

#include "Buff.h"
#include "Types.h"

#include <memory>
#include <string>
#include <vector>

class Board;

// When a piece type earns a buff (README, "Умова за ходами / за очками").
struct BuffRule {
    int movesNeeded;     // every N own moves (extra moves do not count)
    int capturesNeeded;  // every N capture points, or every N captures if perCapture
    bool perCapture;
};

class Piece {
public:
    Piece(Color color, int id);
    virtual ~Piece() = default;

    Color color() const { return color_; }
    int id() const { return id_; }
    int moveCount() const { return moveCount_; }
    const std::vector<int>& pathHistory() const { return path_; }

    void setStartSquare(int sq);
    void recordMove(int to, bool countsForBuffs = true);
    void relocate(int to);   // moved by someone else (swap, resurrection): path only, no counters

    // --- buffs
    virtual BuffRule buffRule() const = 0;
    const std::vector<BuffPtr>& buffs() const { return buffs_; }
    const std::vector<BuffPtr>& pool() const { return pool_; }
    bool hasBuff(const std::string& id) const;
    void setPool(std::vector<BuffPtr> pool) { pool_ = std::move(pool); }
    bool takeFromPool(const std::string& id);   // Buff Draft pick; false if it is not in the pool
    void addBuff(BuffPtr buff);                 // gives a buff directly (debug / tests)
    bool returnToPool(const std::string& id);   // removes an owned buff and puts it back in the pool
    bool dropBuff(const std::string& id);       // removes an owned buff for good (one-time buffs)

    // --- progress towards the next buff
    int buffMoves() const { return buffMoves_; }
    int captureProgress() const { return captureProgress_; }
    void addCaptureProgress(int units) { captureProgress_ += units; }
    bool takeMoveReward();      // true (and spends the progress) if a buff is due by moves
    bool takeCaptureReward();   // same for captures

    virtual bool isPhantom() const { return false; }
    virtual int linkedPieceId() const { return 0; }  // phantom -> its bishop

    // --- state some buffs need
    int ghostOf() const { return ghostOf_; }                       // pawn created by this rook ("пішак-привид")
    void setGhostOf(int rookId) { ghostOf_ = rookId; }
    const std::vector<int>& swapPartners() const { return swapPartners_; }  // king: rooks already swapped with
    void addSwapPartner(int rookId) { swapPartners_.push_back(rookId); }
    // Queen "Ready to promote queen": d12 effects of this turn and the remembered ones.
    const std::vector<int>& rolledEffects() const { return rolled_; }
    void setRolledEffects(std::vector<int> effects) { rolled_ = std::move(effects); }
    const std::vector<int>& rememberedEffects() const { return remembered_; }
    void remember(int effect);
    bool hasEffect(int effect) const;      // rolled this turn or remembered
    int resurrectCharges() const { return resurrectCharges_; }    // d12 effect 8
    void setResurrectCharges(int n) { resurrectCharges_ = n; }
    // Rook -> Queen: the new piece keeps the counters, the path and the buffs (except `skipBuff`).
    void copyStateFrom(const Piece& other, const std::string& skipBuff);

    std::string code() const;

    virtual char symbol() const = 0;    // 'P', 'N', 'B', 'R', 'Q', 'K'
    virtual std::string name() const = 0;
    virtual int value() const = 0;      // capture points (Pawn 1, Knight 3, Bishop 4, Rook 5, Queen 9)
    virtual std::string sanLetter() const;          // letter used in move notation
    virtual bool isRoyal() const { return false; }  // losing it = losing the game
    virtual bool resetsFiftyMoveClock() const { return false; }

    // Prototype: deep copy that keeps all per-piece state.
    virtual std::unique_ptr<Piece> clone() const = 0;

    // Pseudo-legal moves (may still leave the own king in check - Board filters them), buffs included.
    void generateMoves(const Board& board, int from, std::vector<Move>& out) const;

    // Squares this piece attacks (buffs included); used for check detection.
    Bitboard attacks(const Board& board, int from) const;

    // The piece's own rules without buffs (the innermost layer of the Decorator chain).
    virtual void baseMoves(const Board& board, int from, std::vector<Move>& out) const = 0;
    virtual Bitboard baseAttacks(const Board& board, int from) const = 0;

protected:
    // Adds a move to `to` if it is empty or holds an enemy. Returns true if the square was empty.
    bool tryAddStep(const Board& board, int from, int to, std::vector<Move>& out) const;

private:
    void rebuildMovement();

    Color color_;
    int id_;
    int moveCount_ = 0;
    std::vector<int> path_;

    std::vector<BuffPtr> buffs_;
    std::vector<BuffPtr> pool_;
    std::shared_ptr<const Movement> movement_;  // nullptr = no movement buffs (fast path)
    int buffMoves_ = 0;
    int captureProgress_ = 0;

    int ghostOf_ = 0;
    std::vector<int> swapPartners_;
    std::vector<int> rolled_;
    std::vector<int> remembered_;
    int resurrectCharges_ = 0;
};

// Template Method: sliding pieces share the algorithm, subclasses only give directions.
class SlidingPiece : public Piece {
public:
    using Piece::Piece;
    void baseMoves(const Board& board, int from, std::vector<Move>& out) const override;
    Bitboard baseAttacks(const Board& board, int from) const override;
    const std::vector<Direction>& slideDirections() const { return directions(); }

protected:
    virtual const std::vector<Direction>& directions() const = 0;
};

// Template Method: pieces that jump to fixed offsets (Knight, King).
class LeaperPiece : public Piece {
public:
    using Piece::Piece;
    void baseMoves(const Board& board, int from, std::vector<Move>& out) const override;
    Bitboard baseAttacks(const Board& board, int from) const override;

protected:
    virtual const std::vector<Direction>& offsets() const = 0;
};

class Pawn final : public Piece {
public:
    using Piece::Piece;
    char symbol() const override { return 'P'; }
    std::string name() const override { return "Pawn"; }
    int value() const override { return 1; }
    std::string sanLetter() const override { return ""; }
    bool resetsFiftyMoveClock() const override { return true; }
    std::unique_ptr<Piece> clone() const override { return std::make_unique<Pawn>(*this); }
    BuffRule buffRule() const override { return {3, 1, true}; }

    void baseMoves(const Board& board, int from, std::vector<Move>& out) const override;
    Bitboard baseAttacks(const Board& board, int from) const override;

private:
    int forward() const;
    int startRow() const;
    int promotionRow() const;
    int homeRow() const;    // own 1st rank (Bongcloud may not step there)

    // Adds a pawn move to `to`; on the last rank it becomes 4 promotion moves.
    void addAdvance(int from, int to, int captureSquare, std::vector<Move>& out) const;

    friend class AlekhinesGunMovement;
    friend class BongcloudMovement;
};

class Knight final : public LeaperPiece {
public:
    using LeaperPiece::LeaperPiece;
    char symbol() const override { return 'N'; }
    std::string name() const override { return "Knight"; }
    int value() const override { return 3; }
    std::unique_ptr<Piece> clone() const override { return std::make_unique<Knight>(*this); }
    BuffRule buffRule() const override { return {5, 3, false}; }

protected:
    const std::vector<Direction>& offsets() const override;
};

class Bishop final : public SlidingPiece {
public:
    using SlidingPiece::SlidingPiece;
    char symbol() const override { return 'B'; }
    std::string name() const override { return "Bishop"; }
    int value() const override { return 4; }
    std::unique_ptr<Piece> clone() const override { return std::make_unique<Bishop>(*this); }
    BuffRule buffRule() const override { return {5, 4, false}; }

protected:
    const std::vector<Direction>& directions() const override;
};

class Rook final : public SlidingPiece {
public:
    using SlidingPiece::SlidingPiece;
    char symbol() const override { return 'R'; }
    std::string name() const override { return "Rook"; }
    int value() const override { return 5; }
    std::unique_ptr<Piece> clone() const override { return std::make_unique<Rook>(*this); }
    BuffRule buffRule() const override { return {4, 4, false}; }

protected:
    const std::vector<Direction>& directions() const override;
};

class Queen final : public SlidingPiece {
public:
    using SlidingPiece::SlidingPiece;
    char symbol() const override { return 'Q'; }
    std::string name() const override { return "Queen"; }
    int value() const override { return 9; }
    std::unique_ptr<Piece> clone() const override { return std::make_unique<Queen>(*this); }
    BuffRule buffRule() const override { return {5, 5, false}; }

protected:
    const std::vector<Direction>& directions() const override;
};

class King final : public LeaperPiece {
public:
    using LeaperPiece::LeaperPiece;
    char symbol() const override { return 'K'; }
    std::string name() const override { return "King"; }
    int value() const override { return 0; }
    bool isRoyal() const override { return true; }
    std::unique_ptr<Piece> clone() const override { return std::make_unique<King>(*this); }
    BuffRule buffRule() const override { return {3, 1, true}; }

    // Normal king steps + castling.
    void baseMoves(const Board& board, int from, std::vector<Move>& out) const override;

protected:
    const std::vector<Direction>& offsets() const override;

private:
    void tryCastle(const Board& board, int from, bool kingSide, std::vector<Move>& out) const;
};

// Setup Bishop leaves a phantom on the square it gave check from. The phantom attacks like a
// bishop, blocks lines, never moves and disappears at the end of the opponent's next turn.
// Capturing the phantom or its bishop removes both.
class Phantom final : public SlidingPiece {
public:
    Phantom(Color color, int id, int bishopId) : SlidingPiece(color, id), bishopId_(bishopId) {}
    char symbol() const override { return 'F'; }
    std::string name() const override { return "Phantom"; }
    int value() const override { return 0; }
    std::string sanLetter() const override { return "F"; }
    std::unique_ptr<Piece> clone() const override { return std::make_unique<Phantom>(*this); }
    BuffRule buffRule() const override { return {0, 0, false}; }
    bool isPhantom() const override { return true; }
    int linkedPieceId() const override { return bishopId_; }

    void baseMoves(const Board&, int, std::vector<Move>&) const override {}  // never moves

protected:
    const std::vector<Direction>& directions() const override;

private:
    int bishopId_;
};
