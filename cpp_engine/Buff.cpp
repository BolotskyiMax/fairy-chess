#include "Buff.h"

#include "Board.h"
#include "Buffs.h"
#include "Piece.h"

void BaseMovement::generate(const Board& board, const Piece& self, int from, std::vector<Move>& out) const {
    self.baseMoves(board, from, out);
}

Bitboard BaseMovement::attacks(const Board& board, const Piece& self, int from) const {
    return self.baseAttacks(board, from);
}

void addUniqueMove(std::vector<Move>& out, size_t start, const Move& move) {
    for (size_t i = start; i < out.size(); ++i) {
        if (out[i].sameAs(move)) return;
    }
    out.push_back(move);
}

// ---------------------------------------------------------------- catalog

const BuffCatalog& BuffCatalog::instance() {
    static const BuffCatalog catalog;
    return catalog;
}

BuffCatalog::BuffCatalog() {
    add('P', std::make_shared<AlekhinesGun>());
    add('P', std::make_shared<GladIDidntOvercommit>());
    add('P', std::make_shared<Bongcloud>());

    add('B', std::make_shared<BishopMoving>());
    add('B', std::make_shared<SetupBishop>());
    add('B', std::make_shared<CoverMyAngles>());

    add('N', std::make_shared<KingsideKnight>());
    add('N', std::make_shared<EveryoneDeservesProtection>());
    add('N', std::make_shared<WaitForMistake>());

    add('R', std::make_shared<QueenAlmostReady>());
    add('R', std::make_shared<TheyWontExpectThis>());
    add('R', std::make_shared<SendinCastle>());

    add('Q', std::make_shared<DevelopQueen>());
    add('Q', std::make_shared<ReadyToPromoteQueen>());
    add('Q', std::make_shared<CheckmateBuff>());

    add('K', std::make_shared<TheyAlmostHadMe>());
    add('K', std::make_shared<AlmostHadEm>());
    add('K', std::make_shared<ICanImprove>());
}

void BuffCatalog::add(char pieceSymbol, BuffPtr buff) {
    byId_[buff->id()] = buff;
    pools_[pieceSymbol].push_back(std::move(buff));
}

BuffPtr BuffCatalog::find(const std::string& id) const {
    const auto it = byId_.find(id);
    return it == byId_.end() ? nullptr : it->second;
}

std::vector<BuffPtr> BuffCatalog::poolFor(char pieceSymbol) const {
    const auto it = pools_.find(pieceSymbol);
    return it == pools_.end() ? std::vector<BuffPtr>{} : it->second;
}
