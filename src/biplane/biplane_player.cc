// Copyright 2026, David Goodwin. All rights reserved.

#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <iostream>
#include <sstream>

#include "biplane_board.h"
#include "biplane_player.h"
#include "common_error.h"

namespace cifre { namespace biplane {

//
// TurnManager
//
void
TurnManager::RegisterPlayer(cifre::Player* player, NextActionFn fn)
{
  assert(players_[player->Id()] == nullptr);
  assert(player_next_action_internal_[player->Id()] == nullptr);

  players_[player->Id()] = player;
  player_next_action_internal_[player->Id()] = fn;

  players_registered_count_ += 1;
  if (players_registered_count_ == players_.size()) {
    for (size_t idx = 0; idx < players_.size(); ++idx) {
      THROWIF(players_[idx] == nullptr,
              "expected player ID " + std::to_string(idx) + ", got nullptr");
      THROWIF(player_next_action_internal_[idx] == nullptr,
              "expected next-action for player ID " + std::to_string(idx) + ", got nullptr");
    }
  }
}

Action
TurnManager::NextAction(
  const cifre::Player& player, const Board& board, size_t max_game_sideturns_remaining)
{
  assert(players_registered_count_ == players_.size());

  // If training then just return the player's next action.
  if (train_) {
    LOG_GAME(*logger_, board.ToString());
    return player_next_action_internal_[player.Id()](board, max_game_sideturns_remaining);
  }

  // Not training. If 'board' is at the start of the turn then we
  // should have no turns left to execute and we need to get the new
  // turn order.
  if (board.IsStartOfTurn()) {
    assert(turn_order_index_ == turn_order_.size());
    turn_ += 1;
    turn_order_index_ = 0;
    turn_order_ = board.PlayerOrder();

    // For the new turn order, using 'board' as the state, get the
    // action that each player wants to perform.
    assert(board.PlayerOrderIndex() == 0);
    for (size_t idx = 0; idx < turn_order_.size(); ++idx) {
      const size_t pid = turn_order_[idx];
      assert(pid == players_[pid]->Id());

      // FIXME make a copy of 'board' and update so that it is
      // relative to player 'pid'. That puts the board in state
      // relative to 'pid' (and in future the appropriate piece). And
      // sets the board board player-order state so that it is the
      // start of a turn with 'pid' as the active player.
      StateUniquePtr scopy = board.Copy(std::pmr::new_delete_resource());
      Board& bcopy = dynamic_cast<Board&>(*scopy);
      bcopy.SetToPlayerOrder(idx);

      LOG_GAME(*logger_, std::format("\nTurn: {}", turn_));
      LOG_GAME(*logger_, bcopy.ToString());

      turn_order_action_[idx] =
        player_next_action_internal_[pid](bcopy, max_game_sideturns_remaining);
    }
  }

  assert(turn_order_index_ < turn_order_.size());

  // Make sure that the current turn order player is what we expect,
  // and return the action associated with that player. FIXME for
  // multiple pieces?
  assert(player.Id() == turn_order_[turn_order_index_]);
  return turn_order_action_[turn_order_index_++];
}

//
// HumanPlayer
//
std::string
HumanPlayer::Usage() const
{
  std::stringstream sstr;
  sstr << Name() << "- Select your move.\n";
  sstr << "'h' : help\n";
  sstr << "'q' : quit\n";
  sstr << "'s' : show board\n";
  sstr << "'z' : suggest action with alphazero\n";
  sstr << "'<move number>' : Perform maneuver";
  return sstr.str();
}

Action
HumanPlayer::NextAction(const cifre::State& state, size_t max_game_sideturns_remaining) const
{
  const Board& board = dynamic_cast<const Board&>(state);
  return turn_manager_->NextAction(*this, board, max_game_sideturns_remaining);
}

Action
HumanPlayer::NextActionInternal(const Board& board, size_t max_game_sideturns_remaining) const
{
  const auto& action_ids = board.ValidActionIds();
  THROWIF(action_ids.empty(), "player '" + name_ + "' has no valid action to choose from");

  while (true) {
    LOG_GAME_IE(*logger_, Name()  + " (" + Char() + "): ", 0 /* indent */, false /* endline */);

    std::string line;
    std::getline(std::cin, line);
    Action action = board.StringToAction(line);
    if (!board.IsValidAction(action)) {
      action = Action(Action::ActionKind::INVALID);
    }

    switch (action.Kind()) {
    case Action::ActionKind::INVALID:
      LOG_GAME(*logger_, "invalid action");
      LOG_GAME(*logger_, Usage());
      break;

    case Action::ActionKind::HELP:
      LOG_GAME(*logger_, Usage());
      break;

    case Action::ActionKind::SHOW_STATE:
      LOG_GAME(*logger_, board.ToString());
      break;

    case Action::ActionKind::QUERY_ALPHAZERO:
      if (algo_ == nullptr) {
        LOG_GAME(*logger_, "no alphazero model specified, use --alphazero-model");
      }
      else {
        AlphaZeroQuery(board, max_game_sideturns_remaining);
      }
      break;

    case Action::ActionKind::CUSTOM_0:
    case Action::ActionKind::CUSTOM_1:
    case Action::ActionKind::CUSTOM_2:
    case Action::ActionKind::CUSTOM_3:
      break;

    case Action::ActionKind::QUIT:
    case Action::ActionKind::ACTIONID:
      return action;
    }
  }

  // unreachable
  return Action(Action::ActionKind::INVALID);
}

//
// AlgoPlayer
//
Action
AlgoPlayer::NextAction(const cifre::State& state, size_t max_game_sideturns_remaining) const
{
  const Board& board = dynamic_cast<const Board&>(state);
  return turn_manager_->NextAction(*this, board, max_game_sideturns_remaining);
}

Action
AlgoPlayer::NextActionInternal(const Board& board, size_t max_game_sideturns_remaining) const
{
  THROWIF(board.ValidActionIds().empty(),
          "player '" + name_ + "' has no valid action to choose from");

  uint64_t action_id = algo_->NextActionId(board, max_game_sideturns_remaining);
  Action action(Action::ActionKind::ACTIONID, action_id);
  THROWIF(!board.IsValidAction(action),
          "player '" + Name() + "' selected invalid action " + action.ToString());

  LOG_GAME(*logger_, Name() + " (" + Char() + "): " + board.ActionToString(action));

  return action;
}

}} // namespace cifre::biplane
