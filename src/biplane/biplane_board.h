// Copyright 2026, David Goodwin. All rights reserved.
#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>

#include "common_logger.h"
#include "cifre_action.h"
#include "cifre_player.h"
#include "cifre_state.h"
#include "cifre_std.h"
#include "cifre_vec.h"
#include "biplane_shared.h"

namespace cifre { namespace biplane {

static constexpr size_t PLAYER_COUNT = 2;

static constexpr size_t MIN_MAX_DISTANCE = 3;
static constexpr size_t MAX_MAX_DISTANCE = 8;
static constexpr size_t DEFAULT_MAX_DISTANCE = 4;

// For the model inputs there are 8 cell planes (one for each
// orientation) that start at cell plane index 0, and are referred to
// as the "orientation cell planes". Following those are other cell
// planes:
//
//     0-7: orientation cell planes (plane 0 represents
//          AbsoluteOrientation::NORTH, plane 1 represents
//          AbsoluteOrientation::NORTH_EAST, etc.)
//
//       8: normalization cell plane (set to all CELL_ACTIVE if the
//          active player is normalized to FRONT, set to all
//          CELL_EMPTY if the active player is normalized to
//          FRONT-RIGHT).
//
// 9,10,11: "disallowed-direction" cell plane for left, straight,
//          right, set to all CELL_ACTIVE if the opponent player/piece
//          is not allowed to perform an action in the direction for
//          their next action. All of these planes cannot be
//          CELL_ACTIVE as that would imply that the opponent could
//          perform no action.
//
static constexpr size_t CELL_PLANE_COUNT = 12;
static constexpr size_t CELL_PLANE_ORIENTATION_COUNT = 8;
static constexpr size_t CELL_PLANE_NORMALIZATION_IDX = 8;
static constexpr size_t CELL_PLANE_NORMALIZATION_COUNT = 1;
static constexpr size_t CELL_PLANE_OPPONENT_DISALLOWED_IDX = 9;
static constexpr size_t CELL_PLANE_OPPONENT_DISALLOWED_COUNT = 3;
static constexpr size_t CELL_PLANE_OPPONENT_DISALLOWED_LEFT_IDX = 9;
static constexpr size_t CELL_PLANE_OPPONENT_DISALLOWED_STRAIGHT_IDX = 10;
static constexpr size_t CELL_PLANE_OPPONENT_DISALLOWED_RIGHT_IDX = 11;

static constexpr float CELL_EMPTY = 0.0;
static constexpr float CELL_ACTIVE = 1.0;

// Biplane scenarios.
enum class BiplaneScenario {
  RANDOM = 0,
  EQUAL_1V1 = 1
};
static constexpr size_t BIPLANE_SCENARIO_COUNT = 2;
static constexpr BiplaneScenario BIPLANE_SCENARIO_UNKNOWN = BiplaneScenario(BIPLANE_SCENARIO_COUNT);

// Return the string representation of an scenario.
std::string BiplaneScenarioToString(BiplaneScenario scenario);

// Return the scenerio corresponding to name 'str'. Return
// BIPLANE_SCENARIO_UNKNOWN if 'str' does not name a known scenario.
BiplaneScenario StringToBiplaneScenario(const std::string& str);

// Type holding information about order of play for player pieces for
// a turn. FIXME, array needs to include both player ID and piece ID
// once multiple-pieces per player is supported.
using TurnOrder = cifre::array<size_t, PLAYER_COUNT>;

//
// Board
//
// The biplane playing board.
//
// A specialization of State for biplane games. The "board" is a
// limitless 2D grid. Each player has an signed integer [y, x]
// position on the grid and an AbsoluteOrientation. Players' position
// and orientation changes based on the move selected by each player.
//
// The model representation of the board uses CELL_PLANE_COUNT planes
// of a grid of cells. To maintain distance uniformity between
// horizontal and vertical a 3:2 grid policy is used. That is, a
// single step in a straight direction is 3 grid cells and a step in a
// diagonal direction is 2 grid cells. This results in a step length
// of 3 vs ~2.83 respectively which is ~94.3% unformity. The
// max-distance value refers to the number of steps and so the board
// size is based on the value of max-distance * ACTION_STEP_STRAIGHT
// (i.e. 3).
//
// The model representation presents a board that orientations all
// other players relative to the active player. In this relative board
// the active player is always at the center of the board and has an
// orientation of either FRONT ("up" on the relative board) if the
// active player's absolute orientation is north, east, south or west;
// or FRONT-RIGHT if the active player's absolute orientation is
// north-east, south-east, south-west or north-west. The first
// CELL_PLANE_ORIENTATION_COUNT planes place the opponent player(s)
// relative to the active player. The CELL_PLANE_NORMALIZATION_IDX
// plane indicates if the relative board was created by normalizing
// the active player to FRONT or to FRONT-RIGHT.  For example,
// assuming the active player is facing WEST and with max-distance ==
// 3, the cell planes are 19x19, the active player is assumed to be at
// position [9, 9] facing FRONT with other players placed at their
// appropriate relative positions and orientations around the active
// player. Thus for any position and orientation of the players, the
// model representation for the active player is always the relative
// perspective assuming the active player is at center of grid facing
// FRONT or FRONT-RIGHT. The opponent position and orientation is
// represented by a CELL_ACTIVE in the appropriate plane and grid
// position. All other grid positions across all the "direction"
// planes are CELL_EMPTY.
//
// In the Biplane game, each player chooses a move and then those
// moves are executed simultaneously. This execution model requires
// special handling because AZ assumes that players alternate turns
// and from that it builds the game tree and collects data that is
// used to train the model. Thus, in a given game turn one player
// (e.g. P0) will go first and so P1 will actually see what move P0
// chooses before P1 makes their own choice; this is not
// simultaneous. To train the model for simultaneous play we do the
// following:
//
//   - in the board state, note the player order (for example, [ P0,
//     P1 ]; or once we allow multiple pieces per player, [ P0-piece0,
//     P0-piece1, P1-piece0, P1-piece1 ]), and what position in that
//     order the board is in. Once the turn has advanced to the end of
//     the turn, a new order is used which switches the order of play
//     for the next turn ([ P1, P0 ], or [ P1-piece0, P1-piece1,
//     P0-piece0, P0-piece1 ]); thus each player will get equal time
//     being the "second" player with knowledge of the other player's
//     action.
//
//   - only collect training samples for boards that represent
//     start-of-turn where active player has no prior knowledge of
//     what the other player has done, and thus the model is trained
//     only from situations where it has no prior knowledge of what
//     the other player is doing for a given turn.
//
//   - when using trained model for actual game play, the board state
//     is always presented as being at start-of-turn to match how the
//     model was trained.
//
// This class also provides a console representation of the opponent
// relative to the active player.
//
// See cifre::State for information about memory management
// requirements for classes derived from State.
//
class Board : public cifre::State {
public:
  // Create a board based on a given 'max-distance' and 'players',
  // where player ID is the index of a given player in 'players'.
  // 'starting_player_id' indicates the player that will go first.
  Board(
    const std::shared_ptr<Logger>& logger,
    const size_t max_distance, const std::vector<Player*>& players,
    size_t starting_player_id, BiplaneScenario scenario, std::pmr::memory_resource* arena);

  // Destructor
  virtual ~Board() = default;

  // See cifre::State.
  size_t Hash() const override;

  // See cifre::State.
  bool Equal(const State* other) const override;

  // See cifre::State
  StateUniquePtr Copy(std::pmr::memory_resource* arena) const override;
  StateUniquePtr CopyAndUpdate(
    uint64_t action_id, std::pmr::memory_resource* arena) const override;
  void Update(uint64_t action_id) override;
  size_t TotalActionIdCount() const override { return TOTAL_ACTIONID_COUNT; }

  // See cifre::State.
  Action StringToAction(const std::string& str) const override;

  // See cifre::State.
  std::string ActionToString(const Action& action) const override;

  // See cifre::State
  StateTerminalStatus TerminalStatus() const override { return terminal_status_; }

  // See cifre::State
  const std::pmr::vector<uint64_t>& ValidActionIds() const override {
    return valid_action_ids_; }

  // See cifre::State.
  bool IsValidAction(const Action& action) const override;

  // Get the representation of the state suitable for feeding to the
  // model via triton. Returns flattened row-major ordering of the
  // cell values. See cifre::State.
  const FlattenedCells& TritonRepresentation() const override {
    return cells_flattened_;
  }

  // See cifre::State.
  std::string ToString() const override;

  // For training only want to sample states that represent the
  // beginning of a turn. See description above.
  bool AlgorithmFilterTrainingSample() const override {
    return IsStartOfTurn();
  }

  // Return the player ID that represents "no player". By convention
  // this ID is equal to the number of players in the game.
  size_t NoPlayerId() const { return players_.size(); }

  // Return the ID of the active player. See cifre::State.
  size_t ActivePlayerId() const override { return active_player_id_; }

  // Return the active player.
  Player* ActivePlayer() const { return players_[active_player_id_]; }

  // Return the ID of the opponent player. There must be exactly two
  // players, so the opponent ID is the opposite of active player ID.
  size_t OpponentPlayerId() const { return (active_player_id_ == 0) ? 1 : 0; }

  // Return the opponent player.
  Player* OpponentPlayer() const { return players_[OpponentPlayerId()]; }

  // Return true if this board represents the start of a turn.
  bool IsStartOfTurn() const { return(player_order_index_ == 0); }

  // Player order for the turn, and position in that order for this
  // board.
  size_t PlayerOrderIndex() const { return player_order_index_; }
  const TurnOrder& PlayerOrder() const { return player_order_; }

  // Modify the player order so that 'order_index' becomes the start
  // of a turn, set the board to be at the start of the turn, and
  // update the board and order appropriately so that it reflects the
  // new player order, active player, etc.
  void SetToPlayerOrder(size_t order_index);

  // Debug-focused output showing cell-plane values.
  std::string ToDebugString() const;

private:
  // Don't allow default copy constructor or assignment to force the
  // version above that requires an arena. Don't allow move
  // assignment as it does not move the allocator for any pmr
  // containers (move constructor is ok).
  Board(Board&) = delete;
  Board& operator=(Board&) = delete;
  Board(const Board&) = delete;
  Board& operator=(const Board&) = delete;
  Board& operator=(Board&&) = delete;

  // Construct board as a copy of 'other' using 'arena' for memory
  // required by constructed board. This constructor is kept private
  // so that Copy() must be used, see cifre::State.
  Board(const Board& other, std::pmr::memory_resource* arena);

  // Set the value of the cell at the given row, column, and plane.
  void SetCellValueAt(float value, const MatrixCoordinate& pos, size_t plane_idx) {
    assert((pos.Row() >= 0) && (pos.Column() >= 0) &&
           (pos.Row() < int64_t(visible_2d_size_.RowCount())) &&
           (pos.Column() < int64_t(visible_2d_size_.ColumnCount())) &&
           (plane_idx < CELL_PLANE_COUNT));
    cells_[(pos.Row() * visible_2d_size_.ColumnCount() * CELL_PLANE_COUNT) +
           (pos.Column() * CELL_PLANE_COUNT) + plane_idx] = value; }

  // Return the value of the board cell at the given row, column, and
  // plane.
  float CellValueAt(const MatrixCoordinate& pos, size_t plane_idx) const {
    assert((pos.Row() >= 0) && (pos.Column() >= 0) &&
           (pos.Row() < int64_t(visible_2d_size_.RowCount())) &&
           (pos.Column() < int64_t(visible_2d_size_.ColumnCount())) &&
           (plane_idx < CELL_PLANE_COUNT));
    return cells_[(pos.Row() * visible_2d_size_.ColumnCount() * CELL_PLANE_COUNT) +
                  (pos.Column() * CELL_PLANE_COUNT) + plane_idx]; }

  void InitializeScenario(BiplaneScenario scenario);
  void UpdateCellPlanes();
  void UpdateValidActions();
  void UpdateTerminalStatus();

  void ApplyActionToAbsolutePlayer(const size_t player_id, const uint64_t action_id);
  void BoardToAbsolute();
  void BoardToRelative();

  void SetOpponentDisallowedDirectionCellPlane(ActionDirection dir, size_t cell_plane_idx);
  void UnsetOrientationCellPlanes();
  void FillCellPlane(const size_t pidx, const float v);
  bool ValidateCellPlanes(const size_t sidx, const size_t eidx, const float v) const;
  bool ValidateCellPlane(const size_t pidx, const float v) const;

  //
  // IMPORTANT MEMORY MANAGEMENT
  //
  // See cifre::State. The State interface refers to pmr resources to
  // enable player algorithms, like AlphaZero, to efficiently manage
  // memory used for game state. Therefore, if any container class
  // like std::vector is used that allocates its own memory, the pmr
  // version of that container class must be used to avoid memory
  // leaks / corruption.

  // Logger for this board.
  std::shared_ptr<Logger> logger_;

  // Maximum distance between pieces, in grid cells, to stay engaged
  // in the battle.
  const size_t max_cell_distance_;

  // The size of the board that is visible to the active player
  // assumed to be in the center of this visible portion of the board.
  const MatrixSize visible_2d_size_;

  // The players. The player's index in this array is the player ID.
  cifre::array<cifre::Player*, PLAYER_COUNT> players_;

  // For each player the position and orientation of the player's
  // piece. For the active player, position and orientation are actual
  // world values. For all other players position and orientation are
  // relative to the active player.
  cifre::array<MatrixCoordinate, PLAYER_COUNT> player_positions_;
  cifre::array<AbsoluteOrientation, PLAYER_COUNT> player_orientations_;

  // For each player, the last action performed by the player (that
  // is, the action performed in the previous turn.
  cifre::array<uint64_t, PLAYER_COUNT> player_last_actions_;

  // The order of players during this turn, and the index into that
  // order indicating which player is active for the current
  // board.
  size_t player_order_index_;
  TurnOrder player_order_;

  // ID of the currently active player.
  size_t active_player_id_;

  // The status of the board indicating winning condition.
  cifre::StateTerminalStatus terminal_status_;

  // The set of action ids that are valid for the current board.
  std::pmr::vector<uint64_t> valid_action_ids_;

  // 'cells_' is simply a type-casted pointer into 'cells_flattened_'.
  // Size of the board.
  FlattenedCells cells_flattened_;
  float* cells_;
};

}} // namespace cifre::biplane
