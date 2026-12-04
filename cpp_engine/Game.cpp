#include "Game.h"

#include "Buffs.h"

#include <algorithm>
#include <stdexcept>

namespace {
    const MovePhase kMovePhase;
    const ExtraMovePhase kExtraPhase;
    const DraftPhase kDraftPhase;
    const GameOverPhase kOverPhase;
}

const char* statusName(GameStatus status) {
    switch (status) {
        case GameStatus::Playing: return "playing";
        case GameStatus::Check: return "check";
        case GameStatus::Checkmate: return "checkmate";
        case GameStatus::Stalemate: return "stalemate";
        case GameStatus::DrawRepetition: return "draw_repetition";
        case GameStatus::DrawFiftyMoves: return "draw_fifty_moves";
    }
    return "playing";
}

// ---------------------------------------------------------------- State: phases

void TurnPhase::play(Game&, const Move&) const { throw std::runtime_error("No moves now"); }
void TurnPhase::skip(Game&) const { throw std::runtime_error("Nothing to skip"); }
void TurnPhase::pickBuff(Game&, const std::string&) const { throw std::runtime_error("No buff to pick now"); }

std::vector<Move> MovePhase::legalMoves(const Game& game) const { return game.normalMoves(); }
void MovePhase::play(Game& game, const Move& move) const { game.playNormalMove(move); }

std::vector<Move> ExtraMovePhase::legalMoves(const Game& game) const { return game.extraMoves(); }
void ExtraMovePhase::play(Game& game, const Move& move) const { game.playExtraMove(move); }
void ExtraMovePhase::skip(Game& game) const { game.skipExtraMoves(); }

void DraftPhase::pickBuff(Game& game, const std::string& buffId) const { game.pickBuff(buffId); }

// ---------------------------------------------------------------- Command

void GameAction::execute(Game& game) {
    if (after_) {               // redo
        game.restoreState(*after_);
        return;
    }
    before_ = game.saveState();
    perform_(game);
    after_ = game.saveState();  // later this also freezes dice rolls, so redo repeats them exactly
}

void GameAction::undo(Game& game) {
    game.restoreState(*before_);
}

void CommandHistory::execute(std::unique_ptr<GameCommand> command, Game& game) {
    command->execute(game);
    undo_.push_back(std::move(command));
    redo_.clear();
}

bool CommandHistory::undo(Game& game) {
    if (undo_.empty()) return false;
    std::unique_ptr<GameCommand> command = std::move(undo_.back());
    undo_.pop_back();
    command->undo(game);
    redo_.push_back(std::move(command));
    return true;
}

bool CommandHistory::redo(Game& game) {
    if (redo_.empty()) return false;
    std::unique_ptr<GameCommand> command = std::move(redo_.back());
    redo_.pop_back();
    command->execute(game);
    undo_.push_back(std::move(command));
    return true;
}

void CommandHistory::clear() {
    undo_.clear();
    redo_.clear();
}

// ---------------------------------------------------------------- TurnEffects for buffs

class Game::Effects final : public TurnEffects {
public:
    Effects(Game& game, int pieceId) : game_(game), pieceId_(pieceId) {}

    void grantExtraMove(const std::string& triggerKey, int range) override {
        const std::string key = std::to_string(pieceId_) + ":" + triggerKey;
        if (!game_.turn_.usedTriggers.insert(key).second) return;  // once per turn
        game_.turn_.extraQueue.push_back(range);
        game_.turn_.extraPieceId = pieceId_;
    }

    void grantExtraMoves(const std::string& triggerKey, int count) override {
        const std::string key = std::to_string(pieceId_) + ":" + triggerKey;
        if (!game_.turn_.usedTriggers.insert(key).second) return;
        for (int i = 0; i < count; ++i) game_.turn_.extraQueue.push_back(0);
        game_.turn_.extraPieceId = pieceId_;
    }

    int fullyBuffedPieces() const override {
        const int sq = game_.board_->squareOf(pieceId_);
        if (sq == Square::None) return 0;
        return static_cast<int>(game_.turn_.fullyBuffed[colorIndex(game_.board_->pieceAt(sq)->color())].size());
    }

    void leavePhantom(int square) override {
        game_.turn_.phantomFrom = square;
        game_.turn_.phantomBishopId = pieceId_;
    }

private:
    Game& game_;
    int pieceId_;
};

class Game::GainHandler final : public GainEffects {
public:
    explicit GainHandler(Game& game) : game_(game) {}

    void spawnGhostPawn(int rookId) override {
        const int sq = game_.board_->squareOf(rookId);
        if (sq == Square::None) return;
        int alive = 0;
        for (int i = 0; i < 64; ++i) {
            const Piece* p = game_.board_->pieceAt(i);
            alive += p != nullptr && p->ghostOf() == rookId;
        }
        if (alive < kMaxGhostPawns) game_.spawnPawn(sq, game_.board_->pieceAt(sq)->color(), rookId, 1);
    }

    void turnIntoQueen(int pieceId) override {
        const int sq = game_.board_->squareOf(pieceId);
        if (sq == Square::None || game_.board_->pieceAt(sq)->symbol() != 'R') return;
        game_.board_->transformPiece(sq, 'Q', BuffIds::QueenAlmostReady);
    }

private:
    Game& game_;
};

// ---------------------------------------------------------------- Game: setup

Game::Game(std::shared_ptr<const PieceFactory> factory)
    : factory_(std::move(factory)), board_(std::make_unique<Board>(factory_)), phase_(&kMovePhase),
      rng_(std::random_device{}()) {
    newGame();
}

void Game::setSeed(unsigned seed) {
    rng_.seed(seed);
}

RollSet Game::roll() {
    std::uniform_int_distribution<int> d12(1, 12), square(0, 63);
    RollSet r;
    r.d12[0] = d12(rng_);
    do {
        r.d12[1] = d12(rng_);
    } while (r.d12[0] == 10 && r.d12[1] == 10);  // 10 + 10 cannot come up
    r.square[0] = square(rng_);
    r.square[1] = square(rng_);
    return r;
}

void Game::newGame() {
    board_->setupStandard();
    resetHistory();
}

void Game::loadFen(const std::string& fen) {
    auto board = std::make_unique<Board>(factory_);
    board->loadFen(fen);  // throws before anything changes if the FEN is bad
    board_ = std::move(board);
    resetHistory();
}

void Game::resetHistory() {
    moves_.clear();
    san_.clear();
    captured_[0].clear();
    captured_[1].clear();
    repetitions_.clear();
    repetitions_[board_->positionKey()] = 1;
    turn_ = TurnState();
    limbo_.clear();
    for (int c = 0; c < 2; ++c) {
        turn_.nextRolls[c] = roll();
    }
    history_.clear();
    startTurn();
}

bool Game::isOver() const {
    return status_ != GameStatus::Playing && status_ != GameStatus::Check;
}

std::string Game::result() const {
    if (status_ == GameStatus::Checkmate) {
        return board_->sideToMove() == Color::White ? "0-1" : "1-0";
    }
    return isOver() ? "1/2-1/2" : "";
}

int Game::extraMoveSquare() const {
    return phase_ == &kExtraPhase ? board_->squareOf(turn_.extraPieceId) : Square::None;
}

std::vector<int> Game::queenDice(Color side) const {
    for (int sq = 0; sq < 64; ++sq) {
        const Piece* p = board_->pieceAt(sq);
        if (p == nullptr || p->color() != side || !p->hasBuff(BuffIds::ReadyToPromoteQueen)) continue;
        const RollSet& r = turn_.rolls[colorIndex(side)];
        if (p->hasBuff(BuffIds::Checkmate)) return {r.d12[0], r.d12[1]};
        return {r.d12[0]};
    }
    return {};
}

// ---------------------------------------------------------------- player actions

void Game::act(std::function<void(Game&)> action) {
    history_.execute(std::make_unique<GameAction>(std::move(action)), *this);
}

bool Game::tryMove(int from, int to, char promotion, int option, std::string& error) {
    if (isOver()) {
        error = "The game is over";
        return false;
    }
    for (const Move& move : legal_) {
        if (move.matches(from, to, promotion, option)) {
            playMove(move);
            return true;
        }
    }
    error = phase_ == &kDraftPhase ? "Pick a buff first" : "Illegal move";
    return false;
}

void Game::playMove(const Move& move) {
    act([move](Game& g) { g.phase().play(g, move); });
}

bool Game::trySkip(std::string& error) {
    if (!phase_->canSkip()) {
        error = "Nothing to skip";
        return false;
    }
    act([](Game& g) { g.phase().skip(g); });
    return true;
}

bool Game::tryPickBuff(const std::string& buffId, std::string& error) {
    const DraftRequest* draft = currentDraft();
    if (phase_ != &kDraftPhase || draft == nullptr) {
        error = "No buff to pick now";
        return false;
    }
    const Piece* piece = board_->pieceAt(board_->squareOf(draft->pieceId));
    bool inPool = false;
    for (const BuffPtr& b : piece->pool()) inPool = inPool || b->id() == buffId;
    if (!inPool) {
        error = "This buff is not in the piece's pool";
        return false;
    }
    act([buffId](Game& g) { g.phase().pickBuff(g, buffId); });
    return true;
}

bool Game::tryGrantBuff(int square, const std::string& buffId, std::string& error) {
    if (isOver()) {
        error = "The game is over";
        return false;
    }
    const Piece* piece = square >= 0 && square < 64 ? board_->pieceAt(square) : nullptr;
    if (piece == nullptr) {
        error = "No piece on that square";
        return false;
    }
    bool inPool = false;
    for (const BuffPtr& b : piece->pool()) inPool = inPool || b->id() == buffId;
    if (!inPool) {
        error = piece->hasBuff(buffId) ? "The piece already has this buff" : "This buff is not in the piece's pool";
        return false;
    }
    act([square, buffId](Game& g) {
        g.giveBuff(square, buffId);
        // The new buff may change the moves right away; a pending draft may have nothing left to pick.
        if (g.phase_ == &kDraftPhase) g.resolvePhase();
        else g.computeLegal();
    });
    return true;
}

bool Game::trySetDice(int first, int second, std::string& error) {
    if (isOver()) {
        error = "The game is over";
        return false;
    }
    if (first < 1 || first > 12 || second < 1 || second > 12 || (first == 10 && second == 10)) {
        error = "Dice must be 1..12 (not 10 + 10)";
        return false;
    }
    act([first, second](Game& g) {
        RollSet& r = g.turn_.rolls[colorIndex(g.board_->sideToMove())];
        r.d12[0] = first;
        r.d12[1] = second;
        g.applyQueenDice(g.board_->sideToMove());
        g.computeLegal();
    });
    return true;
}

// ---------------------------------------------------------------- turn flow

std::vector<Move> Game::extraMoves() const {
    const int sq = board_->squareOf(turn_.extraPieceId);
    if (sq == Square::None || turn_.extraQueue.empty()) return {};

    const Color side = board_->sideToMove();
    const Bitboard before = checkers(*board_, side);
    const int range = turn_.extraQueue.front();
    std::vector<Move> result;
    for (const Move& move : board_->legalMoves()) {
        if (move.from != sq) continue;  // only the buffed piece makes the extra move
        if (range > 0) {
            const int dist = std::max(std::abs(Square::row(move.to) - Square::row(sq)),
                                      std::abs(Square::col(move.to) - Square::col(sq)));
            if (dist > range) continue;  // d12 effect 5: half range
        }
        Board copy(*board_);
        copy.applyMove(move, MoveMode::Extra);
        // An extra move may not give check: only pieces that were already checking (and did not move) may check.
        const Bitboard allowed = before & ~Square::bit(move.from);
        if ((checkers(copy, side) & ~allowed) == 0) result.push_back(move);
    }
    return result;
}

Bitboard Game::checkers(const Board& board, Color by) const {
    const int king = board.kingSquare(opposite(by));
    if (king == Square::None) return 0;
    const bool ignoreKing = board.pieceAt(king)->hasBuff(BuffIds::AlmostHadEm);
    Bitboard result = 0;
    for (int sq = 0; sq < 64; ++sq) {
        const Piece* p = board.pieceAt(sq);
        if (p == nullptr || p->color() != by || (ignoreKing && p->isRoyal())) continue;
        if (p->attacks(board, sq) & Square::bit(king)) result |= Square::bit(sq);
    }
    return result;
}

std::vector<Move> Game::normalMoves() const {
    std::vector<Move> moves = board_->legalMoves();
    for (const Move& m : freeActions()) moves.push_back(m);
    return moves;
}

// Free teleports before the move: Sendin' castle, Develop Queen and d12 effect 12.
std::vector<Move> Game::freeActions() const {
    std::vector<Move> result;
    const Color side = board_->sideToMove();
    const int king = board_->kingSquare(side);
    const int enemyKing = board_->kingSquare(opposite(side));

    auto legal = [&](const Move& m) {
        Board copy(*board_);
        copy.applyMove(m, MoveMode::Extra);
        if (copy.inCheck(side)) return false;
        // a teleport never gives check
        const int sq = m.to;
        return enemyKing == Square::None || (copy.pieceAt(sq)->attacks(copy, sq) & Square::bit(enemyKing)) == 0;
    };
    auto teleport = [&](int from, int to, int option) {
        Move m;
        m.from = from;
        m.to = to;
        m.teleport = true;
        m.freeAction = true;
        m.option = option;
        if (legal(m)) result.push_back(m);
    };
    auto nextToKing = [&](int from, int option) {
        if (king == Square::None) return;
        for (int dr = -1; dr <= 1; ++dr) {
            for (int dc = -1; dc <= 1; ++dc) {
                const int r = Square::row(king) + dr, c = Square::col(king) + dc;
                if ((dr || dc) && Square::inside(r, c) && board_->isEmpty(Square::make(r, c))) {
                    teleport(from, Square::make(r, c), option);
                }
            }
        }
    };

    for (int sq = 0; sq < 64; ++sq) {
        const Piece* p = board_->pieceAt(sq);
        if (p == nullptr || p->color() != side) continue;
        if (p->hasBuff(BuffIds::SendinCastle)) nextToKing(sq, OptionCastleTeleport);
        if (p->hasEffect(12) && !turn_.kingTeleportUsed) nextToKing(sq, OptionKingTeleport);

        const int allowed = p->hasBuff(BuffIds::Checkmate) ? 2 : 1;
        if (p->hasBuff(BuffIds::DevelopQueen) && turn_.teleportsUsed < allowed) {
            // The square was rolled in advance; if it does not fit, the next fitting one in a fixed order.
            const Bitboard attacked = p->attacks(*board_, sq);
            const int startAt = turn_.rolls[colorIndex(side)].square[turn_.teleportsUsed];
            for (int i = 0; i < 64; ++i) {
                const int to = (startAt + i) % 64;
                if (!(attacked & Square::bit(to)) || !board_->isEmpty(to)) continue;
                const size_t before = result.size();
                teleport(sq, to, OptionDevelopTeleport);
                if (result.size() > before) break;
            }
        }
    }
    return result;
}

void Game::playNormalMove(const Move& move) {
    if (move.freeAction) {
        executeFree(move);
        return;
    }
    turn_.extraQueue.clear();
    executeMove(move, false);
    continueTurn();
}

void Game::executeFree(const Move& move) {
    const Piece* piece = board_->pieceAt(move.from);
    const int id = piece->id();
    std::string san = piece->sanLetter() + Square::name(move.from) + "@" + Square::name(move.to);
    board_->applyMove(move, MoveMode::Extra);   // the turn goes on, the teleport is not counted
    Piece* moved = board_->pieceAtMutable(move.to);
    if (move.option == OptionCastleTeleport) moved->dropBuff(BuffIds::SendinCastle);   // one-time: gone for good
    if (move.option == OptionDevelopTeleport) ++turn_.teleportsUsed;
    if (move.option == OptionKingTeleport) turn_.kingTeleportUsed = true;
    afterTeleport(id);
    addSan(san, true);
    moves_.push_back(move);
    computeLegal();
}

void Game::playExtraMove(const Move& move) {
    turn_.extraQueue.pop_front();
    executeMove(move, true);
    continueTurn();
}

void Game::skipExtraMoves() {
    turn_.extraQueue.clear();
    finishTurn();
}

void Game::pickBuff(const std::string& buffId) {
    const DraftRequest draft = turn_.drafts.front();
    turn_.drafts.pop_front();
    const int sq = board_->squareOf(draft.pieceId);
    if (sq != Square::None) giveBuff(sq, buffId);
    resolvePhase();
}

// The piece takes the buff from its pool, then every buff it owns hears about it
// (They won't expect this -> ghost pawn, Queen almost ready -> becomes a queen).
void Game::giveBuff(int square, const std::string& buffId) {
    Piece* piece = board_->pieceAtMutable(square);
    if (piece == nullptr || !piece->takeFromPool(buffId)) return;
    const int id = piece->id();
    const Color color = piece->color();
    const BuffPtr gained = BuffCatalog::instance().find(buffId);
    if (piece->buffs().size() >= 3) turn_.fullyBuffed[colorIndex(color)].insert(id);

    GainHandler handler(*this);
    const std::vector<BuffPtr> owned = piece->buffs();   // copy: the piece may be replaced
    for (const BuffPtr& b : owned) b->onGained(id, *gained, handler);

    // A queen that gets her dice buffs during her own turn uses this turn's roll right away.
    const bool diceBuff = buffId == BuffIds::ReadyToPromoteQueen || buffId == BuffIds::Checkmate;
    const int sq = board_->squareOf(id);
    if (diceBuff && sq != Square::None && color == board_->sideToMove()) applyDiceTo(sq);
}

// Ghost pawns (They won't expect this) and pawns of d12 effect 11 appear next to `nearSquare`:
// forward first, then sideways, then behind; never on the first or last rank.
void Game::spawnPawn(int nearSquare, Color color, int ghostOf, int count) {
    const int f = color == Color::White ? -1 : 1;
    const int order[8][2] = {{f, 0}, {0, -1}, {0, 1}, {f, -1}, {f, 1}, {-f, 0}, {-f, -1}, {-f, 1}};
    for (const auto& d : order) {
        if (count <= 0) return;
        const int r = Square::row(nearSquare) + d[0], c = Square::col(nearSquare) + d[1];
        if (!Square::inside(r, c) || r == 0 || r == 7) continue;
        const int sq = Square::make(r, c);
        if (!board_->isEmpty(sq)) continue;
        board_->createPiece('P', color, sq);
        if (ghostOf != 0) board_->pieceAtMutable(sq)->setGhostOf(ghostOf);
        --count;
    }
}

void Game::afterTeleport(int pieceId) {
    const int sq = board_->squareOf(pieceId);
    if (sq != Square::None && board_->pieceAt(sq)->hasBuff(BuffIds::TheyWontExpectThis)) {
        GainHandler(*this).spawnGhostPawn(pieceId);
    }
}

void Game::addSan(const std::string& san, bool continuesTurn) {
    if (continuesTurn && turn_.sanOpened && !san_.empty()) san_.back() += " " + san;
    else san_.push_back(san);
    turn_.sanOpened = true;
}

void Game::executeMove(const Move& move, bool extra) {
    const Color side = board_->sideToMove();
    std::string san = sanWithoutSuffix(move);
    const int moverId = board_->pieceAt(move.from)->id();

    // Setup Bishop: the bishop leaves the checking square on its extra move -> a phantom stays there.
    const bool leavesPhantom = extra && turn_.phantomBishopId == moverId && turn_.phantomFrom == move.from && !move.stay;
    turn_.phantomFrom = Square::None;
    turn_.phantomBishopId = 0;

    MoveOutcome outcome = board_->applyMove(move, extra ? MoveMode::Extra : MoveMode::Hold);  // finishTurn() passes the turn
    if (leavesPhantom && board_->isEmpty(move.from)) board_->placePhantom(move.from, side, moverId);

    // Captures -> points for the capturer; resurrection for knights (now) and queens (next turn).
    int captures = 0, points = 0;
    for (auto& removed : outcome.removed) {
        if (removed->isPhantom()) continue;
        ++captures;
        points += removed->value();
        bool comesBack = false;
        for (const BuffPtr& b : removed->buffs()) comesBack = comesBack || b->resurrects();
        if (comesBack) {
            resurrect(std::move(removed));
        } else if (removed->resurrectCharges() > 0) {
            removed->setResurrectCharges(removed->resurrectCharges() - 1);
            limbo_.push_back(std::move(removed));       // d12 effect 8: back after 1 turn
        } else {
            captured_[colorIndex(side)].push_back(removed->code());
        }
    }

    // King <-> rook swap is allowed once per rook.
    if (move.swapCounts) {
        const int kingSq = board_->squareOf(moverId);
        const Piece* rook = board_->pieceAt(move.from);
        if (kingSq != Square::None && rook != nullptr) board_->pieceAtMutable(kingSq)->addSwapPartner(rook->id());
    }
    if (move.isCastling()) afterTeleport(board_->pieceAt(move.rookTo)->id());  // ghost pawn on castling
    if (move.teleport) afterTeleport(moverId);

    const int sq = board_->squareOf(moverId);
    Piece* mover = sq == Square::None ? nullptr : board_->pieceAtMutable(sq);
    const bool promoted = move.promotion != 0 && !move.stay;  // a promoted piece starts clean
    if (mover != nullptr && !promoted) {
        mover->addCaptureProgress(mover->buffRule().perCapture ? captures : points);

        const int enemyKing = board_->kingSquare(opposite(side));
        const bool gaveCheck = enemyKing != Square::None && (mover->attacks(*board_, sq) & Square::bit(enemyKing));
        const MoveEvent event{move, *mover, sq, captures, gaveCheck, extra};
        Effects effects(*this, moverId);
        const std::vector<BuffPtr> buffs = mover->buffs();  // copy: hooks must not see a changing list
        for (const BuffPtr& buff : buffs) buff->onMove(event, effects);
    }

    if (move.stay) san += " (stay)";
    for (int i = 0; i < 64; ++i) {
        if (move.destroy & Square::bit(i)) san += '*';
    }
    if (board_->inCheck(opposite(side))) san += '+';
    addSan(san, true);
    moves_.push_back(move);
}

// README: back to the last free square of its path from which it does not give check;
// if there is none - any free square, but the owner skips a turn.
void Game::resurrect(std::unique_ptr<Piece> piece) {
    for (const BuffPtr& b : piece->buffs()) {
        if (b->resurrects()) {
            piece->returnToPool(b->id());  // spent, back to the pool
            break;
        }
    }
    const Color owner = piece->color();
    const int enemyKing = board_->kingSquare(opposite(owner));
    auto fits = [&](int sq) {
        return board_->isEmpty(sq) &&
               (enemyKing == Square::None || (piece->attacks(*board_, sq) & Square::bit(enemyKing)) == 0);
    };

    int target = Square::None;
    const std::vector<int> path = piece->pathHistory();
    for (auto it = path.rbegin(); it != path.rend() && target == Square::None; ++it) {
        if (fits(*it)) target = *it;
    }
    if (target == Square::None) {
        for (int i = 0; i < 64 && target == Square::None; ++i) {
            const int sq = owner == Color::White ? 63 - i : i;  // from the owner's back rank
            if (fits(sq)) target = sq;
        }
        if (target == Square::None) return;  // the board is full - the piece is lost
        turn_.skipNext[colorIndex(owner)] = true;
    }
    piece->relocate(target);
    board_->placePiece(target, std::move(piece));
}

void Game::continueTurn() {
    if (!turn_.extraQueue.empty() && !extraMoves().empty()) {
        phase_ = &kExtraPhase;
        computeLegal();
        return;
    }
    finishTurn();
}

void Game::finishTurn() {
    const Color side = board_->sideToMove();
    turn_.extraQueue.clear();
    turn_.phantomFrom = Square::None;
    turn_.phantomBishopId = 0;

    // Buffs by moves: right at the end of the turn.
    for (int sq = 0; sq < 64; ++sq) {
        Piece* p = board_->pieceAtMutable(sq);
        if (p != nullptr && p->color() == side && p->takeMoveReward()) turn_.drafts.push_back({p->id(), false});
    }

    board_->passTurn();
    const Color next = board_->sideToMove();

    // Phantoms of the side that moves now have lived through the opponent's turn - they vanish.
    for (int sq = 0; sq < 64; ++sq) {
        const Piece* p = board_->pieceAt(sq);
        if (p != nullptr && p->isPhantom() && p->color() == next) board_->removePiece(sq);
    }

    ++repetitions_[board_->positionKey()];
    startTurn();
}

void Game::startTurn() {
    turn_.usedTriggers.clear();
    turn_.teleportsUsed = 0;
    turn_.kingTeleportUsed = false;
    turn_.sanOpened = false;
    const Color side = board_->sideToMove();
    rollTurn(side);
    returnFromLimbo(side);
    applyQueenDice(side);
    // Buffs by capture points: at the start of the owner's next turn (if the piece is alive), max 1 per turn.
    for (int sq = 0; sq < 64; ++sq) {
        Piece* p = board_->pieceAtMutable(sq);
        if (p != nullptr && p->color() == side && p->takeCaptureReward()) turn_.drafts.push_back({p->id(), true});
    }
    resolvePhase();
}

// This turn uses the rolls made in advance; the side's next turn is rolled now (so it is known early).
void Game::rollTurn(Color side) {
    const int c = colorIndex(side);
    turn_.rolls[c] = turn_.nextRolls[c];
    turn_.nextRolls[c] = roll();
}

// Queens with "Ready to promote queen" get this turn's d12 effects (README, "Ефекти d12").
void Game::applyQueenDice(Color side) {
    for (int sq = 0; sq < 64; ++sq) {
        const Piece* p = board_->pieceAt(sq);
        if (p != nullptr && p->color() == side) applyDiceTo(sq);
    }
}

void Game::applyDiceTo(int sq) {
    static const int kRememberable[] = {1, 2, 4, 5, 6, 7, 9, 12};
    Piece* q = board_->pieceAtMutable(sq);
    const Color side = q->color();
    const RollSet& r = turn_.rolls[colorIndex(side)];
    {
        q->setRolledEffects({});
        q->setResurrectCharges(0);   // effect 8 protects until the owner's next turn
        if (!q->hasBuff(BuffIds::ReadyToPromoteQueen)) return;

        std::vector<int> dice = {r.d12[0]};
        if (q->hasBuff(BuffIds::Checkmate)) dice.push_back(r.d12[1]);
        auto remembered = [&](int e) {
            const std::vector<int>& m = q->rememberedEffects();
            return std::find(m.begin(), m.end(), e) != m.end();
        };
        bool lateGame = true;   // every rememberable effect is already remembered
        for (int e : kRememberable) lateGame = lateGame && remembered(e);

        const bool hasTen = std::find(dice.begin(), dice.end(), 10) != dice.end();
        std::vector<int> active;
        int pawns = 0, charges = 0;
        for (int e : dice) {
            if (e == 10) continue;   // alone: nothing
            const bool rememberable = std::find(std::begin(kRememberable), std::end(kRememberable), e) != std::end(kRememberable);
            if (hasTen && rememberable) q->remember(e);   // the effect paired with 10 stays for the whole game
            if (lateGame && e == 3) q->remember(3);
            const int times = lateGame && (e == 8 || e == 11) ? 2 : 1;
            if (e == 8) charges += times;
            if (e == 11) pawns += times;
            active.push_back(e);
        }
        q->setRolledEffects(active);
        q->setResurrectCharges(charges);
        if (pawns > 0) spawnPawn(sq, side, 0, pawns);
    }
}

// d12 effect 8: a captured queen comes back at the start of its owner's next turn.
void Game::returnFromLimbo(Color side) {
    for (size_t i = 0; i < limbo_.size();) {
        if (limbo_[i]->color() == side) {
            std::unique_ptr<Piece> piece = std::move(limbo_[i]);
            limbo_.erase(limbo_.begin() + static_cast<std::ptrdiff_t>(i));
            resurrect(std::move(piece));
        } else {
            ++i;
        }
    }
}

void Game::resolvePhase() {
    // Drop drafts of pieces that are gone or have nothing left to pick.
    while (!turn_.drafts.empty()) {
        const int sq = board_->squareOf(turn_.drafts.front().pieceId);
        if (sq != Square::None && !board_->pieceAt(sq)->pool().empty()) break;
        turn_.drafts.pop_front();
    }
    if (!turn_.drafts.empty()) {
        phase_ = &kDraftPhase;
        computeLegal();
        return;
    }

    const Color side = board_->sideToMove();
    bool& skip = turn_.skipNext[colorIndex(side)];
    if (skip) {
        skip = false;
        if (!board_->inCheck(side)) {   // a turn cannot be skipped while in check
            addSan("--", false);
            finishTurn();
            return;
        }
    }
    phase_ = &kMovePhase;
    computeLegal();
}

void Game::computeLegal() {
    if (phase_ == &kOverPhase) {   // a finished game stays finished
        legal_.clear();
        return;
    }
    legal_ = phase_->legalMoves(*this);
    const bool check = board_->inCheck(board_->sideToMove());
    status_ = check ? GameStatus::Check : GameStatus::Playing;
    if (phase_ != &kMovePhase) return;

    if (legal_.empty()) {
        status_ = check ? GameStatus::Checkmate : GameStatus::Stalemate;
        if (check && !san_.empty() && san_.back().back() != '#') {
            if (san_.back().back() == '+') san_.back().pop_back();
            san_.back() += '#';
        }
    } else if (repetitions_[board_->positionKey()] >= 3) {
        status_ = GameStatus::DrawRepetition;
    } else if (board_->halfmoveClock() >= 100) {
        status_ = GameStatus::DrawFiftyMoves;
    }
    if (isOver()) {
        legal_.clear();
        phase_ = &kOverPhase;
    }
}

std::string Game::sanWithoutSuffix(const Move& move) const {
    if (move.isCastling()) return Square::col(move.rookFrom) == 7 ? "O-O" : "O-O-O";
    if (move.swapWith != Square::None) {
        return board_->pieceAt(move.from)->sanLetter() + Square::name(move.from) + "<>" + Square::name(move.to);
    }
    if (move.teleport) return board_->pieceAt(move.from)->sanLetter() + Square::name(move.from) + "@" + Square::name(move.to);

    const Piece* piece = board_->pieceAt(move.from);
    std::string san = piece->sanLetter();

    if (san.empty()) {
        // Pawn: captures are written with the file it came from ("exd5").
        if (move.isCapture()) san += Square::name(move.from)[0];
    } else {
        // Disambiguation when two identical pieces can reach the same square ("Nbd7", "R1e2").
        bool clash = false, sameFile = false, sameRank = false;
        for (const Move& other : legal_) {
            if (other.to != move.to || other.from == move.from) continue;
            if (board_->pieceAt(other.from)->code() != piece->code()) continue;
            clash = true;
            sameFile = sameFile || Square::col(other.from) == Square::col(move.from);
            sameRank = sameRank || Square::row(other.from) == Square::row(move.from);
        }
        if (clash) {
            const std::string from = Square::name(move.from);
            if (!sameFile) san += from[0];
            else if (!sameRank) san += from[1];
            else san += from;
        }
    }

    if (move.isCapture()) san += 'x';
    san += Square::name(move.to);
    if (move.promotion != 0) {
        san += '=';
        san += move.promotion;
    }
    return san;
}

// ---------------------------------------------------------------- Memento

std::unique_ptr<GameMemento> Game::saveState() const {
    std::unique_ptr<GameMemento> memento(new GameMemento());
    memento->board_ = board_->clone();
    memento->moves_ = moves_;
    memento->san_ = san_;
    memento->captured_[0] = captured_[0];
    memento->captured_[1] = captured_[1];
    memento->repetitions_ = repetitions_;
    memento->turn_ = turn_;
    memento->phase_ = phase_;
    memento->status_ = status_;
    memento->rng_ = rng_;
    for (const auto& p : limbo_) memento->limbo_.push_back(p->clone());
    return memento;
}

void Game::restoreState(const GameMemento& memento) {
    board_ = memento.board_->clone();  // the memento stays intact for the next undo/redo
    moves_ = memento.moves_;
    san_ = memento.san_;
    captured_[0] = memento.captured_[0];
    captured_[1] = memento.captured_[1];
    repetitions_ = memento.repetitions_;
    turn_ = memento.turn_;
    phase_ = memento.phase_;
    rng_ = memento.rng_;
    limbo_.clear();
    for (const auto& p : memento.limbo_) limbo_.push_back(p->clone());
    legal_ = phase_->legalMoves(*this);
    status_ = memento.status_;
}
