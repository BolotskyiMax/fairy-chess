#include "Buffs.h"

#include "Board.h"
#include "Piece.h"

#include <algorithm>

namespace {
    const Direction kAround[8] = {{-1, -1}, {-1, 0}, {-1, 1}, {0, -1}, {0, 1}, {1, -1}, {1, 0}, {1, 1}};
    const Direction kOrthogonal[4] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    const Direction kKnight[8] = {{-2, -1}, {-2, 1}, {-1, -2}, {-1, 2}, {1, -2}, {1, 2}, {2, -1}, {2, 1}};

    int sign(int x) { return (x > 0) - (x < 0); }
}

// ================================================================ Pawn

AlekhinesGun::AlekhinesGun()
    : Buff(BuffIds::AlekhinesGun, "Alekhine's Gun",
           "Also captures 1 square straight ahead. Together with Bongcloud the pawn moves and "
           "captures in all 8 directions, like a king.") {}

std::shared_ptr<const Movement> AlekhinesGun::decorate(std::shared_ptr<const Movement> inner) const {
    return std::make_shared<AlekhinesGunMovement>(std::move(inner));
}

void AlekhinesGunMovement::generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const {
    const size_t start = out.size();
    inner_->generate(board, self, from, out);
    const auto* pawn = dynamic_cast<const Pawn*>(&self);
    if (pawn == nullptr) return;

    const int r = Square::row(from) + pawn->forward();
    const int c = Square::col(from);
    if (!Square::inside(r, c)) return;
    const int ahead = Square::make(r, c);
    if (!board.isCapturable(ahead, self.color())) return;

    std::vector<Move> extra;
    pawn->addAdvance(from, ahead, ahead, extra);
    for (const Move& m : extra) addUniqueMove(out, start, m);
}

Bitboard AlekhinesGunMovement::attacks(const Board& board, const Piece& self, int from) const {
    Bitboard result = inner_->attacks(board, self, from);
    const auto* pawn = dynamic_cast<const Pawn*>(&self);
    if (pawn == nullptr) return result;
    const int r = Square::row(from) + pawn->forward();
    const int c = Square::col(from);
    if (Square::inside(r, c)) result |= Square::bit(Square::make(r, c));
    return result;
}

Bongcloud::Bongcloud()
    : Buff(BuffIds::Bongcloud, "Bongcloud",
           "Steps 1 square in any direction without capturing, or swaps places with an adjacent "
           "own pawn. Never steps back to its own first rank; from the 2nd rank it may push 2 "
           "squares again; promotes on any move to the last rank.") {}

std::shared_ptr<const Movement> Bongcloud::decorate(std::shared_ptr<const Movement> inner) const {
    return std::make_shared<BongcloudMovement>(std::move(inner));
}

void BongcloudMovement::generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const {
    const size_t start = out.size();
    inner_->generate(board, self, from, out);
    const auto* pawn = dynamic_cast<const Pawn*>(&self);
    if (pawn == nullptr) return;
    const bool alsoCaptures = self.hasBuff(BuffIds::AlekhinesGun);  // the "cure" for the pacifism

    for (const Direction& d : kAround) {
        const int r = Square::row(from) + d.dRow;
        const int c = Square::col(from) + d.dCol;
        if (!Square::inside(r, c) || r == pawn->homeRow()) continue;
        const int to = Square::make(r, c);

        std::vector<Move> extra;
        if (board.isEmpty(to)) {
            pawn->addAdvance(from, to, Square::None, extra);
        } else if (alsoCaptures && board.isCapturable(to, self.color())) {
            pawn->addAdvance(from, to, to, extra);
        } else {
            const Piece* other = board.pieceAt(to);
            if (other->color() == self.color() && other->symbol() == 'P') {
                Move swap;
                swap.from = from;
                swap.to = to;
                swap.swapWith = to;
                extra.push_back(swap);
            }
        }
        for (const Move& m : extra) addUniqueMove(out, start, m);
    }
}

Bitboard BongcloudMovement::attacks(const Board& board, const Piece& self, int from) const {
    Bitboard result = inner_->attacks(board, self, from);
    const auto* pawn = dynamic_cast<const Pawn*>(&self);
    if (pawn == nullptr || !self.hasBuff(BuffIds::AlekhinesGun)) return result;
    for (const Direction& d : kAround) {
        const int r = Square::row(from) + d.dRow;
        const int c = Square::col(from) + d.dCol;
        if (Square::inside(r, c) && r != pawn->homeRow()) result |= Square::bit(Square::make(r, c));
    }
    return result;
}

GladIDidntOvercommit::GladIDidntOvercommit()
    : Buff(BuffIds::GladIDidntOvercommit, "Glad I didn't overcommit",
           "When capturing, choose: step onto the captured piece's square or stay where you are.", 1) {}

std::shared_ptr<const Movement> GladIDidntOvercommit::decorate(std::shared_ptr<const Movement> inner) const {
    return std::make_shared<GladMovement>(std::move(inner));
}

void GladMovement::generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const {
    const size_t start = out.size();
    inner_->generate(board, self, from, out);
    const size_t end = out.size();
    for (size_t i = start; i < end; ++i) {
        if (!out[i].isCapture() || out[i].stay) continue;
        Move stay = out[i];
        stay.stay = true;
        stay.option = OptionStay;
        stay.promotion = 0;           // the pawn does not reach the last rank
        stay.enPassantTarget = Square::None;
        addUniqueMove(out, start, stay);
    }
}

// ================================================================ Bishop

BishopMoving::BishopMoving()
    : Buff(BuffIds::BishopMoving, "Let's get that bishop moving",
           "A capture gives +1 extra move (once per turn).") {}

void BishopMoving::onMove(const MoveEvent& event, TurnEffects& effects) const {
    if (event.captures > 0) effects.grantExtraMove(id());
}

SetupBishop::SetupBishop()
    : Buff(BuffIds::SetupBishop, "Setup Bishop",
           "Giving check gives +1 extra move (once per turn). A phantom stays on the square the "
           "check came from: it keeps the check and blocks lines until the end of the next turn. "
           "Capturing the phantom or the bishop removes both.") {}

void SetupBishop::onMove(const MoveEvent& event, TurnEffects& effects) const {
    if (!event.gaveCheck) return;
    effects.grantExtraMove(id());
    effects.leavePhantom(event.square);
}

CoverMyAngles::CoverMyAngles()
    : Buff(BuffIds::CoverMyAngles, "I'll cover my angles",
           "Also moves and captures 1 square in a straight line (can change its square colour).") {}

std::shared_ptr<const Movement> CoverMyAngles::decorate(std::shared_ptr<const Movement> inner) const {
    return std::make_shared<CoverMyAnglesMovement>(std::move(inner));
}

void CoverMyAnglesMovement::generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const {
    inner_->generate(board, self, from, out);
    for (const Direction& d : kOrthogonal) {
        const int r = Square::row(from) + d.dRow;
        const int c = Square::col(from) + d.dCol;
        if (!Square::inside(r, c)) continue;
        const int to = Square::make(r, c);
        Move m;
        m.from = from;
        m.to = to;
        if (board.isEmpty(to)) {
            out.push_back(m);
        } else if (board.isCapturable(to, self.color())) {
            m.captureSquare = to;
            out.push_back(m);
        }
    }
}

Bitboard CoverMyAnglesMovement::attacks(const Board& board, const Piece& self, int from) const {
    Bitboard result = inner_->attacks(board, self, from);
    for (const Direction& d : kOrthogonal) {
        const int r = Square::row(from) + d.dRow;
        const int c = Square::col(from) + d.dCol;
        if (Square::inside(r, c)) result |= Square::bit(Square::make(r, c));
    }
    return result;
}

// ================================================================ Knight

void KnightPathMovement::generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const {
    // Kingside Knight alone builds the paths; with "I like to wait..." that layer does it (with destroying).
    if (!destroys_ && self.hasBuff(BuffIds::WaitForMistake)) {
        inner_->generate(board, self, from, out);
        return;
    }
    const size_t start = out.size();
    inner_->generate(board, self, from, out);
    const std::vector<Move> jumps(out.begin() + static_cast<std::ptrdiff_t>(start), out.end());
    out.resize(start);

    const int r = Square::row(from);
    const int c = Square::col(from);
    for (const Move& jump : jumps) {
        const int dr = Square::row(jump.to) - r;
        const int dc = Square::col(jump.to) - c;
        const int sr = sign(dr), sc = sign(dc);
        int pathA[2], pathB[2];  // A = long leg first, B = short leg first
        if (dr == 2 || dr == -2) {
            pathA[0] = Square::make(r + sr, c);      pathA[1] = Square::make(r + 2 * sr, c);
            pathB[0] = Square::make(r, c + sc);      pathB[1] = Square::make(r + sr, c + sc);
        } else {
            pathA[0] = Square::make(r, c + sc);      pathA[1] = Square::make(r, c + 2 * sc);
            pathB[0] = Square::make(r + sr, c);      pathB[1] = Square::make(r + sr, c + sc);
        }

        auto withPath = [&](const int path[2], int option) {
            Move m = jump;
            m.option = option;
            m.via1 = path[0];
            m.via2 = path[1];
            m.jumpedOver = !board.isEmpty(path[0]) || !board.isEmpty(path[1]);
            m.destroy = 0;
            if (destroys_) {
                for (int i = 0; i < 2; ++i) {
                    if (board.isCapturable(path[i], self.color())) m.destroy |= Square::bit(path[i]);
                }
            }
            return m;
        };
        const Move a = withPath(pathA, OptionNormal);
        const Move b = withPath(pathB, OptionAltPath);
        out.push_back(a);
        if (a.jumpedOver != b.jumpedOver || a.destroy != b.destroy) out.push_back(b);
    }
}

KingsideKnight::KingsideKnight()
    : Buff(BuffIds::KingsideKnight, "Kingside Knight",
           "If the jump passes over any piece: +1 extra move (once per turn). You choose which way "
           "the L goes.", 1) {}

std::shared_ptr<const Movement> KingsideKnight::decorate(std::shared_ptr<const Movement> inner) const {
    return std::make_shared<KnightPathMovement>(std::move(inner), false);
}

void KingsideKnight::onMove(const MoveEvent& event, TurnEffects& effects) const {
    if (event.move.jumpedOver) effects.grantExtraMove(id());
}

EveryoneDeservesProtection::EveryoneDeservesProtection()
    : Buff(BuffIds::EveryoneDeservesProtection, "Everyone deserves protection",
           "When captured, the knight comes back to the last free square of its path (one that "
           "does not give check). The buff is spent and returns to the pool.") {}

WaitForMistake::WaitForMistake()
    : Buff(BuffIds::WaitForMistake, "I like to wait for my opponent to make a mistake",
           "Destroys every enemy piece it jumps over (except the king). Any capture gives +1 "
           "extra move (once per turn).", 1) {}

std::shared_ptr<const Movement> WaitForMistake::decorate(std::shared_ptr<const Movement> inner) const {
    return std::make_shared<KnightPathMovement>(std::move(inner), true);
}

void WaitForMistake::onMove(const MoveEvent& event, TurnEffects& effects) const {
    if (event.captures > 0) effects.grantExtraMove(id());
}

// ================================================================ Rook

QueenAlmostReady::QueenAlmostReady()
    : Buff(BuffIds::QueenAlmostReady, "Queen almost ready",
           "The rook becomes a queen. It keeps its rook buffs; the rest of its pool is replaced "
           "by the queen's buffs.") {}

void QueenAlmostReady::onGained(int ownerId, const Buff& gained, GainEffects& effects) const {
    if (&gained == this) effects.turnIntoQueen(ownerId);
}

TheyWontExpectThis::TheyWontExpectThis()
    : Buff(BuffIds::TheyWontExpectThis, "They won't expect this",
           "Creates a ghost pawn next to the rook now, with every later buff, on castling and on "
           "every teleport (max 5). Ghost pawns are normal pawns, but this rook moves through them.") {}

std::shared_ptr<const Movement> TheyWontExpectThis::decorate(std::shared_ptr<const Movement> inner) const {
    return std::make_shared<GhostPassMovement>(std::move(inner));
}

void TheyWontExpectThis::onGained(int ownerId, const Buff& gained, GainEffects& effects) const {
    (void)gained;  // this buff itself or any later one
    effects.spawnGhostPawn(ownerId);
}

namespace {
    bool isOwnGhost(const Board& board, int sq, const Piece& self) {
        const Piece* p = board.pieceAt(sq);
        return p != nullptr && p->color() == self.color() && p->ghostOf() == self.id();
    }
}

void GhostPassMovement::generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const {
    const size_t start = out.size();
    inner_->generate(board, self, from, out);
    const auto* slider = dynamic_cast<const SlidingPiece*>(&self);
    if (slider == nullptr) return;
    for (const Direction& d : slider->slideDirections()) {
        bool passed = false;   // only squares behind a ghost are new
        int r = Square::row(from) + d.dRow, c = Square::col(from) + d.dCol;
        for (; Square::inside(r, c); r += d.dRow, c += d.dCol) {
            const int to = Square::make(r, c);
            Move m;
            m.from = from;
            m.to = to;
            if (board.isEmpty(to)) {
                if (passed) addUniqueMove(out, start, m);
                continue;
            }
            if (isOwnGhost(board, to, self)) {
                passed = true;
                continue;
            }
            if (passed && board.isCapturable(to, self.color())) {
                m.captureSquare = to;
                addUniqueMove(out, start, m);
            }
            break;
        }
    }
}

Bitboard GhostPassMovement::attacks(const Board& board, const Piece& self, int from) const {
    Bitboard result = inner_->attacks(board, self, from);
    const auto* slider = dynamic_cast<const SlidingPiece*>(&self);
    if (slider == nullptr) return result;
    for (const Direction& d : slider->slideDirections()) {
        for (int r = Square::row(from) + d.dRow, c = Square::col(from) + d.dCol; Square::inside(r, c); r += d.dRow, c += d.dCol) {
            const int sq = Square::make(r, c);
            result |= Square::bit(sq);
            if (!board.isEmpty(sq) && !isOwnGhost(board, sq, self)) break;
        }
    }
    return result;
}

SendinCastle::SendinCastle()
    : Buff(BuffIds::SendinCastle, "Sendin' castle",
           "Once per game: teleport to a free square next to your king without using up the turn.") {}

// ================================================================ Queen

DevelopQueen::DevelopQueen()
    : Buff(BuffIds::DevelopQueen, "Develop Queen",
           "Before the move you may teleport the queen to a random free square it attacks (never "
           "giving check), then make your normal move.") {}

ReadyToPromoteQueen::ReadyToPromoteQueen()
    : Buff(BuffIds::ReadyToPromoteQueen, "Ready to promote queen",
           "At the start of each turn a d12 is rolled: the queen gets a weaker copy of another "
           "piece's buff for this turn (see the d12 table).", 1) {}

std::shared_ptr<const Movement> ReadyToPromoteQueen::decorate(std::shared_ptr<const Movement> inner) const {
    return std::make_shared<QueenEffectsMovement>(std::move(inner));
}

void ReadyToPromoteQueen::onMove(const MoveEvent& event, TurnEffects& effects) const {
    if (event.piece.hasEffect(4) && event.gaveCheck) effects.grantExtraMove("d12_4");
    if (event.piece.hasEffect(5) && event.captures > 0) effects.grantExtraMove("d12_5", 3);  // half range
}

CheckmateBuff::CheckmateBuff()
    : Buff(BuffIds::Checkmate, "Checkmate",
           "All the queen's rolls are doubled: 2 d12 effects per turn, 2 Develop Queen teleports.") {}

bool D12::knightMoves(const Piece& q) { return q.hasEffect(1) || q.hasEffect(6); }
bool D12::capturesBanned(const Piece& q) { return q.hasEffect(3) && !knightMoves(q); }
int D12::jumps(const Piece& q) { return (q.hasEffect(7) ? 1 : 0) + (q.hasEffect(9) ? 1 : 0); }

std::string D12::describe(int effect) {
    switch (effect) {
        case 1: case 6: return "Also moves like a knight; cancels the capture ban of effect 3.";
        case 2: return "Captures a neighbouring piece without moving.";
        case 3: return "No captures this turn; may teleport to any free square (that is the move).";
        case 4: return "A check by the queen gives +1 extra move.";
        case 5: return "A capture by the queen gives +1 extra move (up to 3 squares).";
        case 7: case 9: return "May jump over 1 piece while moving (7 and 9 together: 2).";
        case 8: return "If the queen is captured, it comes back at the start of your next turn.";
        case 10: return "Alone does nothing; with a second die the other effect is remembered for good.";
        case 11: return "A new pawn appeared next to the queen.";
        case 12: return "Free teleport next to your king, then the queen still moves.";
        default: return "";
    }
}

void QueenEffectsMovement::generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const {
    const size_t start = out.size();
    inner_->generate(board, self, from, out);
    const int r0 = Square::row(from), c0 = Square::col(from);

    auto add = [&](int to, bool capture) {
        Move m;
        m.from = from;
        m.to = to;
        if (capture) m.captureSquare = to;
        addUniqueMove(out, start, m);
    };

    if (D12::knightMoves(self)) {                       // 1, 6
        for (const Direction& d : kKnight) {
            const int r = r0 + d.dRow, c = c0 + d.dCol;
            if (!Square::inside(r, c)) continue;
            const int to = Square::make(r, c);
            if (board.isEmpty(to)) add(to, false);
            else if (board.isCapturable(to, self.color())) add(to, true);
        }
    }
    if (self.hasEffect(2)) {                            // capture a neighbour without moving
        for (const Direction& d : kAround) {
            const int r = r0 + d.dRow, c = c0 + d.dCol;
            if (!Square::inside(r, c)) continue;
            const int to = Square::make(r, c);
            if (!board.isCapturable(to, self.color())) continue;
            Move m;
            m.from = from;
            m.to = to;
            m.captureSquare = to;
            m.stay = true;
            m.option = OptionStay;
            addUniqueMove(out, start, m);
        }
    }
    if (const int jumps = D12::jumps(self)) {           // 7, 9: jump over pieces while sliding
        for (const Direction& d : kAround) {
            int left = jumps;
            for (int r = r0 + d.dRow, c = c0 + d.dCol; Square::inside(r, c); r += d.dRow, c += d.dCol) {
                const int to = Square::make(r, c);
                if (board.isEmpty(to)) {
                    add(to, false);
                    continue;
                }
                if (board.isCapturable(to, self.color())) add(to, true);
                if (left-- == 0) break;
            }
        }
    }
    if (self.hasEffect(3)) {                            // teleport anywhere (this is the turn's move)
        for (int to = 0; to < 64; ++to) {
            if (!board.isEmpty(to)) continue;
            Move m;
            m.from = from;
            m.to = to;
            m.teleport = true;
            m.option = OptionAnyTeleport;
            out.push_back(m);
        }
    }
    if (D12::capturesBanned(self)) {                    // 3: no captures this turn
        size_t keep = start;
        for (size_t i = start; i < out.size(); ++i) {
            if (!out[i].isCapture()) out[keep++] = out[i];
        }
        out.resize(keep);
    }
}

Bitboard QueenEffectsMovement::attacks(const Board& board, const Piece& self, int from) const {
    Bitboard result = inner_->attacks(board, self, from);
    const int r0 = Square::row(from), c0 = Square::col(from);
    if (D12::knightMoves(self)) {
        for (const Direction& d : kKnight) {
            const int r = r0 + d.dRow, c = c0 + d.dCol;
            if (Square::inside(r, c)) result |= Square::bit(Square::make(r, c));
        }
    }
    if (const int jumps = D12::jumps(self)) {
        for (const Direction& d : kAround) {
            int left = jumps;
            for (int r = r0 + d.dRow, c = c0 + d.dCol; Square::inside(r, c); r += d.dRow, c += d.dCol) {
                const int sq = Square::make(r, c);
                result |= Square::bit(sq);
                if (!board.isEmpty(sq) && left-- == 0) break;
            }
        }
    }
    return result;
}

// ================================================================ King

TheyAlmostHadMe::TheyAlmostHadMe()
    : Buff(BuffIds::TheyAlmostHadMe, "They almost had me",
           "The king swaps places with one of its rooks at any distance (once per rook, not out "
           "of check and not into check). Counts as a move for both.") {}

std::shared_ptr<const Movement> TheyAlmostHadMe::decorate(std::shared_ptr<const Movement> inner) const {
    return std::make_shared<RookSwapMovement>(std::move(inner));
}

void RookSwapMovement::generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const {
    inner_->generate(board, self, from, out);
    if (board.inCheck(self.color())) return;
    const std::vector<int>& used = self.swapPartners();
    for (int sq = 0; sq < 64; ++sq) {
        const Piece* p = board.pieceAt(sq);
        if (p == nullptr || p->color() != self.color() || p->symbol() != 'R') continue;
        if (std::find(used.begin(), used.end(), p->id()) != used.end()) continue;
        Move m;
        m.from = from;
        m.to = sq;
        m.swapWith = sq;
        m.swapCounts = true;
        m.option = OptionRookSwap;
        out.push_back(m);
    }
}

AlmostHadEm::AlmostHadEm()
    : Buff(BuffIds::AlmostHadEm, "Almost had 'em",
           "The king may stand next to the enemy king, giving check. If both kings have this buff, "
           "they may simply stand next to each other.") {}

ICanImprove::ICanImprove()
    : Buff(BuffIds::ICanImprove, "I can improve some abilities",
           "+1 extra king move for every own piece that has ever had 3 buffs at once (max +4).") {}

void ICanImprove::onMove(const MoveEvent& event, TurnEffects& effects) const {
    if (event.extraMove) return;
    const int count = std::min(4, effects.fullyBuffedPieces());
    if (count > 0) effects.grantExtraMoves(id(), count);
}
