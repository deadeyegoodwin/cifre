// Copyright 2026, David Goodwin. All rights reserved.

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>

#include "biplane_board.h"
#include "common_error.h"
#include "common_random.h"
#include "common_util.h"

namespace cifre { namespace biplane {

//
// Board
//
Board::Board(
  const std::shared_ptr<Logger>& logger,
  const size_t max_distance, const std::vector<Player*>& players,
  size_t starting_player_id, BiplaneScenario scenario,
  std::pmr::memory_resource* arena) :
  logger_(logger), max_cell_distance_(max_distance * ACTION_STEP_STRAIGHT),
  visible_2d_size_((max_cell_distance_ * 2) + 1, (max_cell_distance_ * 2) + 1),
  active_player_id_(starting_player_id),
  terminal_status_(cifre::StateTerminalStatus::TerminalKind::NON_TERMINAL),
  valid_action_ids_(arena), cells_flattened_(arena)
{
  THROWIF(max_distance < MIN_MAX_DISTANCE,
          "max-distance must be >= " + std::to_string(MIN_MAX_DISTANCE));
  THROWIF(max_distance > MAX_MAX_DISTANCE,
          "max-distance must be <= " + std::to_string(MAX_MAX_DISTANCE));

  THROWIF(players.size() != PLAYER_COUNT, "exactly 2 players are required");
  THROWIF(NoPlayerId() != PLAYER_COUNT, "exactly 2 players are required");
  THROWIF(active_player_id_ >= NoPlayerId(),
          "invalid starting player index " + std::to_string(active_player_id_));

  for (size_t idx = 0; idx < PLAYER_COUNT; ++idx) {
    players_[idx] = players[idx];
  }

#ifndef NDEBUG
  for (size_t pidx = 0; pidx < players_.size(); ++pidx) {
    assert(players_[pidx]->Id() == pidx);
  }
#endif

  // A new board always starts with the move order in the turn being
  // active-player (which is set to starting-player above) followed by
  // other player.
  player_order_index_ = 0;
  player_order_ = { active_player_id_, OpponentPlayerId() };

  // Set players initial absolute positions, orientations, etc. based
  // on the chosen 'scenario'.
  while (true) {
    InitializeScenario(scenario);

    // Update terminal status for the initial position using absolute
    // positions/orientations.
    terminal_status_ = cifre::StateTerminalStatus::TerminalKind::NON_TERMINAL;
    UpdateTerminalStatus();
    if ((scenario != BiplaneScenario::RANDOM) ||
        (terminal_status_.Kind() == cifre::StateTerminalStatus::TerminalKind::NON_TERMINAL)) {
      break;
    }
  }

  THROWIF(terminal_status_.Kind() != cifre::StateTerminalStatus::TerminalKind::NON_TERMINAL,
          "scenario initial state is a game ending position");

  // Convert non-active players to relative...
  BoardToRelative();

  // Initialize cell planes based on players initial state.
  cells_flattened_.resize(CELL_PLANE_COUNT * visible_2d_size_.ElementCount() * sizeof(float));
  cells_ = reinterpret_cast<float*>(cells_flattened_.data());
  UpdateCellPlanes();

  // Initialize 'valid_action_ids_' based on the initial state.
  valid_action_ids_.reserve(TotalActionIdCount());
  UpdateValidActions();

#ifndef NDEBUG
  LOG_DEBUG(*logger_, "==== Initial Board ====\n" + ToString() + "\n========");
  for (size_t idx = 0; idx < PLAYER_COUNT; ++idx) {
    LOG_DEBUG(
      *logger_,
      players_[idx]->Name() + " (p" + std::to_string(idx) + "), " +
      "abs position [" + player_positions_[idx].ToString() + "] " +
      AbsoluteOrientationToShortString(player_orientations_[idx]));
  }
  LOG_DEBUG(*logger_, "==== Initial Model Input ====\n" + ToDebugString() + "\n========");
#endif
}

Board::Board(const Board& other, std::pmr::memory_resource* arena) :
  logger_(other.logger_), max_cell_distance_(other.max_cell_distance_),
  visible_2d_size_(other.visible_2d_size_), players_(other.players_),
  player_positions_(other.player_positions_), player_orientations_(other.player_orientations_),
  player_last_actions_(other.player_last_actions_),
  player_order_index_(other.player_order_index_), player_order_(other.player_order_),
  active_player_id_(other.active_player_id_), terminal_status_(other.terminal_status_),
  valid_action_ids_(other.valid_action_ids_.begin(), other.valid_action_ids_.end(), arena),
  cells_flattened_(arena), cells_(nullptr)
{
  // WARNING: this does not copy 'cells_flattened_' or 'cells_'.
}

size_t
Board::Hash() const
{
  constexpr uint64_t mulp = 2654435789;
  uint64_t hash = 104395301;

  // FIXME, for more than PLAYER_COUNT == 2. Specifically how to
  // cannonically order the hashing. Perhaps need to base the ordering
  // on relative position to active player so that a board that
  // differs only in the player ID or the relatively positioned pieces
  // hashes to the same value.

  // Must be included, see cifre::State.
  hash += (active_player_id_ * mulp) ^ (hash >> 23);

  const size_t nonactive_player_id = OpponentPlayerId();

  // Include an indication of active player being in a NSEW
  // orientation or a "diagonal" orientation. This corresponds to the
  // normalization cell plane that indicates how the active player is
  // normalized.
  if (HasNSEWNormalization(player_orientations_[active_player_id_])) {
    hash += mulp ^ (hash >> 23);
  }

  // Include relative position and orientation of every player, except
  // for the active player. The active player's position and
  // orientation are normalized consistently across every game board
  // so no need to include active player.
  hash += MatrixCoordinateHash()(player_positions_[nonactive_player_id]) ^ (hash >> 23);
  hash += (size_t(player_orientations_[nonactive_player_id]) * mulp) ^ (hash >> 23);

  // Include indication of the action directions that the opponent is
  // disallowed from performing.
  const uint64_t nonactive_last_action = player_last_actions_[nonactive_player_id];
  if (ActionIdToNextActionDisallowedDirection(nonactive_last_action, ActionDirection::LEFT)) {
    hash += ((size_t(ActionDirection::LEFT) + 1) * mulp) ^ (hash >> 23);
  }
  if (ActionIdToNextActionDisallowedDirection(nonactive_last_action, ActionDirection::STRAIGHT)) {
    hash += ((size_t(ActionDirection::STRAIGHT) + 1) * mulp) ^ (hash >> 23);
  }
  if (ActionIdToNextActionDisallowedDirection(nonactive_last_action, ActionDirection::RIGHT)) {
    hash += ((size_t(ActionDirection::RIGHT) + 1) * mulp) ^ (hash >> 23);
  }

  // Where this board is in the turn order is important to
  // differentiate because even if the board is otherwise the same,
  // whose turn it is must be differentiated.
  hash += (player_order_index_ * mulp) ^ (hash >> 23);
  for (size_t idx = 0; idx < player_order_.size(); ++idx) {
    hash += (player_order_[idx] * mulp) ^ (hash >> 23);
  }

  return hash ^ (hash << 37);
}

bool
Board::Equal(const State* other) const
{
  // See comments in Board::Hash().
  if (active_player_id_ != other->ActivePlayerId()) {
    return false;
  }

  const Board* ob = static_cast<const Board*>(other);

  if (HasNSEWNormalization(player_orientations_[active_player_id_]) !=
      HasNSEWNormalization(ob->player_orientations_[active_player_id_])) {
    return false;
  }

  const size_t nonactive_player_id = OpponentPlayerId();

  if ((player_positions_[nonactive_player_id] != ob->player_positions_[nonactive_player_id]) ||
      (player_orientations_[nonactive_player_id] != ob->player_orientations_[nonactive_player_id])) {
    return false;
  }

  const uint64_t nonactive_last_action = player_last_actions_[nonactive_player_id];
  const uint64_t ob_nonactive_last_action = ob->player_last_actions_[nonactive_player_id];
  if (ActionIdToNextActionDisallowedDirection(nonactive_last_action, ActionDirection::LEFT) !=
      ActionIdToNextActionDisallowedDirection(ob_nonactive_last_action, ActionDirection::LEFT)) {
    return false;
  }
  if (ActionIdToNextActionDisallowedDirection(nonactive_last_action, ActionDirection::STRAIGHT) !=
      ActionIdToNextActionDisallowedDirection(ob_nonactive_last_action, ActionDirection::STRAIGHT)) {
    return false;
  }
  if (ActionIdToNextActionDisallowedDirection(nonactive_last_action, ActionDirection::RIGHT) !=
      ActionIdToNextActionDisallowedDirection(ob_nonactive_last_action, ActionDirection::RIGHT)) {
    return false;
  }

  if (player_order_index_ != ob->player_order_index_) {
    return false;
  }
  for (size_t idx = 0; idx < player_order_.size(); ++idx) {
    if (player_order_[idx] != ob->player_order_[idx]) {
      return false;
    }
  }

  return true;
}

StateUniquePtr
Board::Copy(std::pmr::memory_resource* arena) const
{
  void* buffer = arena->allocate(sizeof(Board), alignof(Board));
  Board* nb = new(buffer) Board(*this, arena);

  // The copy constructor does not copy 'cells_flattened_' or set
  // 'cells_', so we need to do it explicitly.
  nb->cells_flattened_.assign(cells_flattened_.begin(), cells_flattened_.end());
  nb->cells_ = reinterpret_cast<float*>(nb->cells_flattened_.data());

  return StateUniquePtr(nb, StateDeleter<Board>(arena));
}

StateUniquePtr
Board::CopyAndUpdate(uint64_t action_id, std::pmr::memory_resource* arena) const
{
  void* buffer = arena->allocate(sizeof(Board), alignof(Board));
  Board* nb = new(buffer) Board(*this, arena);

  // The copy constructor does not copy 'cells_flattened_' or set
  //  'cells_', which is what we want because those values will be set
  //  by Update() and so copying them would be wasteful as they will
  //  be overwritten.
  nb->cells_flattened_.resize(CELL_PLANE_COUNT * visible_2d_size_.ElementCount() * sizeof(float));
  nb->cells_ = reinterpret_cast<float*>(nb->cells_flattened_.data());

  nb->Update(action_id);

  return StateUniquePtr(nb, StateDeleter<Board>(arena));
}

void
Board::Update(uint64_t action_id)
{
  UnsetOrientationCellPlanes();

  // Update the board for the new active player.
  //
  // 1) convert non-active players to absolute coordinates, 2)
  // determine the new active player and update the player-order
  // appropriately, 3) convert non-active players to relative
  // coordinates.
  BoardToAbsolute();
  ApplyActionToAbsolutePlayer(active_player_id_, action_id);

  // If this board represents the state at the end of a turn, then
  // update the terminal status.
  if (player_order_index_ == (player_order_.size() - 1)) {
    UpdateTerminalStatus();
  }

  // If the game is over then don't update the active player, leave it
  // as the player that went last in the turn.
  if (terminal_status_.Kind() == cifre::StateTerminalStatus::TerminalKind::NON_TERMINAL) {
    // Use player-order to get active player for this new board.  If
    // the board now represents the state at the start of a turn, then
    // reverse the player ordering for this newly-started turn.
    assert(player_order_index_ < player_order_.size());
    player_order_index_ += 1;

    if (player_order_index_ == player_order_.size()) {
      player_order_index_ = 0;
      player_order_ = { player_order_[1], player_order_[0] };
    }
  }

  active_player_id_ = player_order_[player_order_index_];

  BoardToRelative();
  UpdateCellPlanes();
  UpdateValidActions();

  LOG_DEBUG(*logger_, "==== Next Player Model Input ====\n" + ToDebugString() + "\n========");
}

bool
Board::IsValidAction(const Action& action) const
{
  switch (action.Kind()) {
  case Action::ActionKind::INVALID:
    return false;

  case Action::ActionKind::HELP:
  case Action::ActionKind::QUIT:
  case Action::ActionKind::SHOW_STATE:
  case Action::ActionKind::QUERY_ALPHAZERO:
  case Action::ActionKind::CUSTOM_0:
  case Action::ActionKind::CUSTOM_1:
  case Action::ActionKind::CUSTOM_2:
  case Action::ActionKind::CUSTOM_3:
    return true;

  case Action::ActionKind::ACTIONID:
    return std::find(
      valid_action_ids_.begin(), valid_action_ids_.end(), action.ActionId()) != valid_action_ids_.end();
  }

  return false;
}

Action
Board::StringToAction(const std::string& str) const
{
  std::string posstr(str);
  common::Trim(posstr);

  // Parse 1 character strings
  if (posstr.size() == 1) {
    switch (posstr[0]) {
    case 'h':
    case '?': return Action(Action::ActionKind::HELP);
    case 'q': return Action(Action::ActionKind::QUIT);
    case 's': return Action(Action::ActionKind::SHOW_STATE);
    case 'z': return Action(Action::ActionKind::QUERY_ALPHAZERO);
    case 'd': return Action(Action::ActionKind::CUSTOM_0);
    default:
      break;
    }
  }

  // Moves can be given either as the full name or as a number.
  const uint64_t aid = StringToActionId(str);
  if (aid < TOTAL_ACTIONID_COUNT) {
    return Action(Action::ActionKind::ACTIONID, aid);
  }

  try {
    int num = std::stoi(str);
    if ((num >= 0) && (uint64_t(num) < TOTAL_ACTIONID_COUNT)) {
      return Action(Action::ActionKind::ACTIONID, uint64_t(num));
    }
  }
  catch (...) {
  }

  return Action(Action::ActionKind::INVALID);
}

std::string
Board::ActionToString(const Action& action) const
{
  if (action.Kind() != Action::ActionKind::ACTIONID) {
    return action.ToString();
  }

  return ActionIdToString(action.ActionId());
}

std::string
Board::ToString() const
{
  std::stringstream sstr;
  const size_t ch_width = (visible_2d_size_.ColumnCount() * 5) + 1;

  const int64_t orientation_idx =
    (HasNSEWNormalization(player_orientations_[active_player_id_])) ?
    int64_t(player_orientations_[active_player_id_]) :
    (int64_t(player_orientations_[active_player_id_]) - 1);

  std::string ul_label = AbsoluteOrientationToString(IndexToAbsoluteOrientation(orientation_idx - 1));
  std::string up_label = AbsoluteOrientationToString(IndexToAbsoluteOrientation(orientation_idx));
  std::string ur_label = AbsoluteOrientationToString(IndexToAbsoluteOrientation(orientation_idx + 1));
  if (HasNSEWNormalization(player_orientations_[active_player_id_])) {
    up_label += "[FRONT]";
  }
  else {
    ur_label += "[FRONT]";
  }

  size_t label_size = ul_label.size() + up_label.size() + ur_label.size();
  size_t pre_dash_count = (ch_width - label_size - 4) / 2;
  size_t post_dash_count = ch_width - pre_dash_count - label_size - 4;

  // Board.
  sstr
    << ul_label << " " << std::string(pre_dash_count, '-')
    << " " << up_label << " "
    << std::string(post_dash_count, '-') << " " << ur_label;

  for (int64_t row_idx = max_cell_distance_; row_idx >= -(int64_t(max_cell_distance_)); --row_idx) {
    sstr << "\n|";
    for (int64_t col_idx = -(int64_t(max_cell_distance_)); col_idx <= int64_t(max_cell_distance_); ++col_idx) {
      if ((row_idx == 0) && (col_idx == 0)) {
        sstr << (HasNSEWNormalization(player_orientations_[active_player_id_]) ? "|" : "/");
      } else {
        sstr << " ";
      }
      bool found = false;
      for (size_t idx = 0; idx < PLAYER_COUNT; ++idx) {
        if ((idx != active_player_id_) &&
            (player_positions_[idx] == MatrixCoordinate(row_idx, col_idx))) {
          MatrixCoordinate abs_pos = player_positions_[idx];
          AbsoluteOrientation abs_orient = player_orientations_[idx];
          RelativePositionToAbsolute(
            player_positions_[active_player_id_], player_orientations_[active_player_id_],
            abs_pos, abs_orient);
          std::string ss = AbsoluteOrientationToShortString(abs_orient);
          if (ss.size() < 2) { ss.append(" "); }
          sstr << ss.substr(0, 2);
          found = true;
          break;
        }
      }

      if (!found) {
        sstr << "  ";
      }
      if ((row_idx == 0) && (col_idx == 0)) {
        sstr << (HasNSEWNormalization(player_orientations_[active_player_id_]) ? "|" : "/");
      } else {
        sstr << " ";
      }
      sstr << "|";
    }
  }

  const std::string dl_label = AbsoluteOrientationToString(IndexToAbsoluteOrientation(orientation_idx + 5));
  const std::string dn_label = AbsoluteOrientationToString(IndexToAbsoluteOrientation(orientation_idx + 4));
  const std::string dr_label = AbsoluteOrientationToString(IndexToAbsoluteOrientation(orientation_idx + 3));
  label_size = dl_label.size() + dn_label.size() + dr_label.size();
  pre_dash_count = (ch_width - label_size - 4) / 2;
  post_dash_count = ch_width - pre_dash_count - label_size - 4;
  // Board.
  sstr
    << "\n"
    << dl_label << " " << std::string(pre_dash_count, '-')
    << " " << dn_label << " "
    << std::string(post_dash_count, '-') << " " << dr_label;

  const bool disallowed_left =
    ActionIdToNextActionDisallowedDirection(player_last_actions_[active_player_id_], ActionDirection::LEFT);
  const bool disallowed_straight =
    ActionIdToNextActionDisallowedDirection(player_last_actions_[active_player_id_], ActionDirection::STRAIGHT);
  const bool disallowed_right =
    ActionIdToNextActionDisallowedDirection(player_last_actions_[active_player_id_], ActionDirection::RIGHT);
  if (disallowed_left || disallowed_straight || disallowed_right) {
    sstr
      << "\n" << players_[active_player_id_]->Name() << " (p" << active_player_id_ << ")"
      << " cannot choose action in direction(s):";
    if (disallowed_left) {
      sstr << " left";
    }
    if (disallowed_straight) {
      sstr << " straight";
    }
    if (disallowed_right) {
      sstr << " right";
    }
  }

  return sstr.str();
}

std::string
Board::ToDebugString() const
{
  std::stringstream sstr;

  sstr
    << "Active: " << ActivePlayer()->Name() << " (p" << active_player_id_ << "), "
    << "last action: " << ActionIdToString(player_last_actions_[active_player_id_]) << "\n";
  sstr
    << "Non-active: " << OpponentPlayer()->Name() << " (p" << OpponentPlayerId() << "), "
    << "last action: " << ActionIdToString(player_last_actions_[OpponentPlayerId()]) << "\n";

  // 'piece_id_chars' is the number of characters in a cell dedicated
  // to showing piece IDs. So a value of 3 indicates 2 piece IDs plus
  // comma (e.g. "1,8").
  const size_t piece_id_chars = 3;
  const size_t ch_width = (visible_2d_size_.ColumnCount() * (piece_id_chars + 3)) - 1;

  sstr << " " << std::string(ch_width, '-');
  for (size_t y = visible_2d_size_.RowCount(); y > 0; --y) {
    sstr << "\n|";
    for (size_t x = 0; x < visible_2d_size_.ColumnCount(); ++x) {
      sstr << ((((y - 1) == max_cell_distance_) && (x == max_cell_distance_)) ? "-" : " ");

      const MatrixCoordinate pos(y - 1, x);

      // Collect the direction piece IDs for [y,x].
      std::string cstr;
      for (size_t idx = 0; idx < CELL_PLANE_ORIENTATION_COUNT; ++idx) {
        const float v = CellValueAt(pos, idx);
        assert((v == CELL_ACTIVE) || (v == CELL_EMPTY));
        if (v == CELL_ACTIVE) {
          if (!cstr.empty()) {
            cstr += ",";
          }
          cstr += std::to_string(idx);
        }
      }

      if (cstr.size() > piece_id_chars) {
        cstr = std::string(piece_id_chars, '*');
      } else if (cstr.size() < piece_id_chars) {
        cstr += std::string(piece_id_chars - cstr.size(), ' ');
      }

      sstr << cstr;
      sstr << ((((y - 1) == max_cell_distance_) && (x == max_cell_distance_)) ? "-" : " ") << "|";
    }
  }
  sstr << "\n " << std::string(ch_width, '-');

  sstr
    << "\nNormalization: "
    << ((CellValueAt(MatrixCoordinate(0, 0), CELL_PLANE_NORMALIZATION_IDX) == CELL_ACTIVE) ?
        "NORTH" : "NORTH-EAST");
  sstr
    << "\nOpponent-disallowed-left plane: "
    << ((CellValueAt(MatrixCoordinate(0, 0), CELL_PLANE_OPPONENT_DISALLOWED_LEFT_IDX) == CELL_ACTIVE) ?
        "ACTIVE" : "EMPTY");
  sstr
    << "\nOpponent-disallowed-straight plane: "
    << ((CellValueAt(MatrixCoordinate(0, 0), CELL_PLANE_OPPONENT_DISALLOWED_STRAIGHT_IDX) == CELL_ACTIVE) ?
        "ACTIVE" : "EMPTY");
  sstr
    << "\nOpponent-disallowed-right plane: "
    << ((CellValueAt(MatrixCoordinate(0, 0), CELL_PLANE_OPPONENT_DISALLOWED_RIGHT_IDX) == CELL_ACTIVE) ?
        "ACTIVE" : "EMPTY");

  return sstr.str();
}

void
Board::UpdateValidActions()
{
  size_t vaids_count;
  const auto& vaids =
    ActionIdToValidNextActionIds(player_last_actions_[active_player_id_], vaids_count);
  valid_action_ids_.resize(vaids_count);
  std::copy_n(vaids.begin(), vaids_count, valid_action_ids_.begin());

#ifndef NDEBUG
  {
    std::string dups;
    THROWIF(!ValidateUniqueActionIds(valid_action_ids_, &dups),
            "duplicate valid action IDs: " + dups);
  }
#endif
}

void
Board::UpdateTerminalStatus()
{
  // Check winning conditions and set 'terminal_status_'. Player
  // positions and orientations are assumed to be absolute
  // ('player_positions_' and 'player_orientations_)'.

  // If any player is off the board, then players have "lost each
  // other in the clouds", for now just start them again at a neutral
  // position. FIXME this only makes sense when each player has a
  // single piece.
  bool lost_in_clouds = false;
  for (size_t idx = 0; idx < PLAYER_COUNT; ++idx) {
    if (idx != active_player_id_) {
      const MatrixCoordinate& rel_pos = player_positions_[idx] - player_positions_[active_player_id_];
      if ((abs(rel_pos.Row()) > max_cell_distance_) || (abs(rel_pos.Column()) > max_cell_distance_)) {
        lost_in_clouds = true;
        break;
      }
    }
  }

  if (lost_in_clouds) {
    InitializeScenario(BiplaneScenario::EQUAL_1V1);
  }

  // Compare pairs of players...
  for (size_t cidx = 0; cidx < PLAYER_COUNT; ++cidx) {
    for (size_t ridx = 0; ridx < PLAYER_COUNT; ++ridx) {
      if (cidx == ridx) { continue; }

      // Determine 'ridx' position/orientation relative to 'cidx'.
      MatrixCoordinate rpos = player_positions_[ridx];
      AbsoluteOrientation rorient = player_orientations_[ridx];
      AbsolutePositionToRelative(
        player_positions_[cidx], player_orientations_[cidx], rpos, rorient);

      // If 'cidx' is normalized to NSEW and relative position from
      // 'cidx' to 'ridx' is along positive "y", then 'ridx' is shot.
      if (HasNSEWNormalization(player_orientations_[cidx])) {
        if ((rpos.Row() >= 1) && (rpos.Column() == 0)) {
          terminal_status_ =
            cifre::StateTerminalStatus(
              cifre::StateTerminalStatus::TerminalKind::WINNER, cidx);
          return;
        }
      }
      // If 'cidx' is normalized to diagonal and relative position
      // from 'cidx' to 'ridx' is along positive "x","y" diagonal,
      // then 'ridx' is shot.
      else if ((rpos.Row() >= 1) && (rpos.Row() == rpos.Column())) {
        terminal_status_ =
          cifre::StateTerminalStatus(
            cifre::StateTerminalStatus::TerminalKind::WINNER, cidx);
        return;
      }
    }
  }

  // Otherwise make sure the terminal status is NON_TERMINAL.
  THROWIF(
    terminal_status_.Kind() != cifre::StateTerminalStatus::TerminalKind::NON_TERMINAL,
    "expected NON_TERMINAL status, got " + terminal_status_.ToString());
}

void
Board::UpdateCellPlanes()
{
  // Set the cells representing the gameboard to show where each
  // opponent piece is relative to the active player.
  for (size_t idx = 0; idx < PLAYER_COUNT; ++idx) {
    if (idx != active_player_id_) {
      // Player may have flown off the board so need to check before
      // attempting to set the cell.
      const MatrixCoordinate& pos = player_positions_[idx];
      if ((abs(pos.Row()) <= max_cell_distance_) && (abs(pos.Column()) <= max_cell_distance_)) {
        SetCellValueAt(
          CELL_ACTIVE, pos + max_cell_distance_, size_t(player_orientations_[idx]));
      }
    }
  }

  // Set normalization plane appropriately for orientation of active
  // player.
  const float north_normalized = (
    (HasNSEWNormalization(player_orientations_[active_player_id_])) ? CELL_ACTIVE : CELL_EMPTY);
  if (north_normalized != CellValueAt(MatrixCoordinate(0, 0), CELL_PLANE_NORMALIZATION_IDX)) {
    FillCellPlane(CELL_PLANE_NORMALIZATION_IDX, north_normalized);
  }
  assert(ValidateCellPlane(CELL_PLANE_NORMALIZATION_IDX, north_normalized));

  // If the non-active player has a disallowed action direction, then
  // set the appropriate cell plane to CELL_ACTIVE, otherwise CELL_EMPTY.
  SetOpponentDisallowedDirectionCellPlane(
    ActionDirection::LEFT, CELL_PLANE_OPPONENT_DISALLOWED_LEFT_IDX);
  SetOpponentDisallowedDirectionCellPlane(
    ActionDirection::STRAIGHT, CELL_PLANE_OPPONENT_DISALLOWED_STRAIGHT_IDX);
  SetOpponentDisallowedDirectionCellPlane(
    ActionDirection::RIGHT, CELL_PLANE_OPPONENT_DISALLOWED_RIGHT_IDX);
}

void
Board::ApplyActionToAbsolutePlayer(const size_t player_id, const uint64_t action_id)
{
  // NOTE: player positions and orientations must be absolute.
  assert(player_id < PLAYER_COUNT);
  assert(action_id < TOTAL_ACTIONID_COUNT);

  MatrixCoordinate position_delta;
  AbsoluteOrientation new_orientation;
  ActionIdToAbsoluteOutcome(action_id, player_orientations_[player_id],
                            position_delta, new_orientation);

  player_positions_[player_id] += position_delta;
  player_orientations_[player_id] = new_orientation;
  player_last_actions_[player_id] = action_id;
}

void
Board::SetToPlayerOrder(size_t order_index)
{
  UnsetOrientationCellPlanes();

  // Set all players to absolute, then reorder the player order so
  // that 'order_index' becomes the turn-starting order.
  BoardToAbsolute();

  // FIXME for now it is enough to just set the active player based on
  // 'order_index', once we have multiple pieces will be more
  // complicated.
  assert(order_index < player_order_.size());
  if (player_order_[order_index] == active_player_id_) {
    player_order_index_ = 0;
    player_order_ = { active_player_id_, OpponentPlayerId() };
  }
  else {
    player_order_index_ = 0;
    player_order_ = { OpponentPlayerId(), active_player_id_ };
  }

  active_player_id_ = player_order_[player_order_index_];

  BoardToRelative();
  UpdateCellPlanes();
  UpdateValidActions();
}

void
Board::SetOpponentDisallowedDirectionCellPlane(
  ActionDirection dir, size_t cell_plane_idx)
{
  const float disallowed_cv =
    (ActionIdToNextActionDisallowedDirection(
      player_last_actions_[OpponentPlayerId()], dir) ? CELL_ACTIVE : CELL_EMPTY);
  if (disallowed_cv != CellValueAt(MatrixCoordinate(0, 0), cell_plane_idx)) {
    FillCellPlane(cell_plane_idx, disallowed_cv);
  }
  assert(ValidateCellPlane(cell_plane_idx, disallowed_cv));
}

void
Board::UnsetOrientationCellPlanes()
{
  // Unset the cells on the direction cell planes representing where
  // each opponent piece is currently at relative to the active
  // player. This should result in all cells of the direction cell
  // planes being CELL_EMPTY. For performance we do it explicilty
  // instead of just zeroing the entire array.
  for (size_t idx = 0; idx < PLAYER_COUNT; ++idx) {
    if (idx != active_player_id_) {
      const MatrixCoordinate& pos = player_positions_[idx];
      if ((abs(pos.Row()) <= max_cell_distance_) && (abs(pos.Column()) <= max_cell_distance_)) {
        SetCellValueAt(
          CELL_EMPTY, pos + max_cell_distance_, size_t(player_orientations_[idx]));
      }
    }
  }
  assert(ValidateCellPlanes(0, CELL_PLANE_ORIENTATION_COUNT, CELL_EMPTY));
}

void
Board::BoardToAbsolute()
{
  // Convert relative positions and orientations to absolute.
  for (size_t idx = 0; idx < PLAYER_COUNT; ++idx) {
    if (idx != active_player_id_) {
      RelativePositionToAbsolute(
        player_positions_[active_player_id_], player_orientations_[active_player_id_],
        player_positions_[idx], player_orientations_[idx]);
    }
  }
}

void
Board::BoardToRelative()
{
  for (size_t idx = 0; idx < PLAYER_COUNT; ++idx) {
    if (idx != active_player_id_) {
      AbsolutePositionToRelative(
        player_positions_[active_player_id_], player_orientations_[active_player_id_],
        player_positions_[idx], player_orientations_[idx]);
    }
  }
}

void
Board::FillCellPlane(const size_t pidx, const float v)
{
  for (size_t y = 0; y < visible_2d_size_.RowCount(); ++y) {
    for (size_t x = 0; x < visible_2d_size_.ColumnCount(); ++x) {
      SetCellValueAt(v, MatrixCoordinate(y, x), pidx);
    }
  }
}

bool
Board::ValidateCellPlanes(const size_t sidx, const size_t eidx, const float v) const
{
  for (size_t idx = sidx; idx < eidx; ++idx) {
    if (!ValidateCellPlane(idx, v)) {
      return false;
    }
  }

  return true;
}

bool
Board::ValidateCellPlane(const size_t pidx, const float v) const
{
  for (size_t y = 0; y < visible_2d_size_.RowCount(); ++y) {
    for (size_t x = 0; x < visible_2d_size_.ColumnCount(); ++x) {
      if (CellValueAt(MatrixCoordinate(y, x), pidx) != v) {
        return false;
      }
    }
  }

  return true;
}

std::string
BiplaneScenarioToString(BiplaneScenario scenario)
{
  switch (scenario) {
  case BiplaneScenario::RANDOM: return "RANDOM";
  case BiplaneScenario::EQUAL_1V1: return "EQUAL_1V1";
  }

  return "<unknown>";
}

BiplaneScenario
StringToBiplaneScenario(const std::string& str)
{
  std::string lstr(str);
  common::ToUpper(lstr);
  for (size_t idx = 0; idx < BIPLANE_SCENARIO_COUNT; ++idx) {
    if (lstr == BiplaneScenarioToString(BiplaneScenario(idx))) {
      return BiplaneScenario(idx);
    }
  }

  return BIPLANE_SCENARIO_UNKNOWN;
}

void
Board::InitializeScenario(BiplaneScenario scenario)
{
  static common::Random rand;

  switch (scenario) {
    // Position and orientation random for each player. To do this we
    // put the first player at [0,0] NORTH absolute and then randomly
    // place the other players around.
    case BiplaneScenario::RANDOM: {
      player_positions_[0] = MatrixCoordinate(0, 0);
      player_orientations_[0] = AbsoluteOrientation::NORTH;
      player_last_actions_[0] = ACTION_STRAIGHT;

      for (size_t idx = 1; idx < PLAYER_COUNT; ++idx) {
        player_positions_[idx] =
          MatrixCoordinate(rand(size_t(0), visible_2d_size_.RowCount() - 1) - max_cell_distance_,
                           rand(size_t(0), visible_2d_size_.ColumnCount() - 1) - max_cell_distance_);
        player_orientations_[idx] = AbsoluteOrientation(rand(size_t(0), ABSOLUTE_ORIENTATION_COUNT - 1));
        player_last_actions_[idx] = ACTION_STRAIGHT;
      }
    }
    break;

    // 1v1 pieces starting in neutral position relative to each other.
    case BiplaneScenario::EQUAL_1V1: {
      for (size_t idx = 0; idx < PLAYER_COUNT; ++idx) {
        if (idx == active_player_id_) {
          player_positions_[idx] = MatrixCoordinate(0, 0);
          player_orientations_[idx] = AbsoluteOrientation::NORTH;
        }
        else {
          player_positions_[idx] = MatrixCoordinate(max_cell_distance_ - 1, max_cell_distance_ - 1);
          player_orientations_[idx] = AbsoluteOrientation::WEST;
        }
        player_last_actions_[idx] = ACTION_STRAIGHT;
      }
    }
    break;
  }
}

}} // namespace cifre::biplane
