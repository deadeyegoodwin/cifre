// Copyright 2026, David Goodwin. All rights reserved.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <type_traits>

#include "cifre_logger.h"
#include "cifre_player.h"
#include "cifre_state.h"

namespace cifre { namespace biplane {

using NextActionFn = std::function<Action(const Board&, size_t)>;

//
// TurnManager
//
// Manages simultaneous play over a turn. A single manager is shared
// across all players in the game. At the beginning of every turn it
// collects the actions from every player based on the begin-of-turn
// board, and then provides those actions as needed by NextActionId
// over the play of the turn.
//
class TurnManager {
public:
  TurnManager(const std::shared_ptr<Logger>& logger, bool train) :
    logger_(logger), train_(train), players_registered_count_(0),
    turn_(0), turn_order_index_(std::tuple_size_v<TurnOrder>) {
    players_.fill(nullptr);
    player_next_action_internal_.fill(nullptr);
  }

  // Called after all players have been registered vis RegisterPlayer.
  void Finalize() const;
  void RegisterPlayer(cifre::Player* player, NextActionFn fn);

  Action NextAction(
    const cifre::Player& player, const Board& board, size_t max_game_sideturns_remaining);

private:
  std::shared_ptr<Logger> logger_;
  bool train_;

  // Count of players registered with this manager.
  size_t players_registered_count_;

  // The players. The player's index in this array is the player ID.
  cifre::array<cifre::Player*, PLAYER_COUNT> players_;

  // For each player a function that can be invoked to call the
  // player's NextActionInternal function. The function's index in
  // this array is the player ID.
  cifre::array<NextActionFn, PLAYER_COUNT> player_next_action_internal_;

  size_t turn_;
  size_t turn_order_index_;
  TurnOrder turn_order_;
  cifre::array<Action, std::tuple_size_v<TurnOrder>> turn_order_action_;
};

//
// HumanPlayer
//
// An biplane player controlled by a human.
//
class HumanPlayer : public cifre::HumanPlayer {
public:
  // Create 'name'd human player.
  HumanPlayer(const std::shared_ptr<Logger>& logger,
              size_t id, const std::string& name,
              const std::shared_ptr<cifre::Algo>& algo,
              const std::shared_ptr<TurnManager>& turn_manager) :
    cifre::HumanPlayer(logger, id, name, algo), turn_manager_(turn_manager) {
    turn_manager_->RegisterPlayer(
      this, [this](const Board& b, size_t m) { return this->NextActionInternal(b, m); });
  }

  // See cifre::Player::NextAction().
  Action NextAction(const cifre::State& state, size_t max_game_sideturns_remaining) const override;

private:
  Action NextActionInternal(const Board& board, size_t max_game_sideturns_remaining) const;
  std::string Usage() const;
  mutable std::shared_ptr<TurnManager> turn_manager_;
};

//
// AlgoPlayer
//
// An biplane player controlled by an algorithm.
//
class AlgoPlayer : public cifre::AlgoPlayer {
public:
  // Create 'name'd algorithmic player.
  AlgoPlayer(const std::shared_ptr<Logger>& logger,
             size_t id, const std::string& name, const std::shared_ptr<cifre::Algo>& algo,
             const std::shared_ptr<TurnManager>& turn_manager) :
    cifre::AlgoPlayer(logger, id, name, algo), turn_manager_(turn_manager) {
    turn_manager_->RegisterPlayer(
      this, [this](const Board& b, size_t m) { return this->NextActionInternal(b, m); });
  }

  // See cifre::Player::NextAction().
  Action NextAction(const cifre::State& state, size_t max_game_sideturns_remaining) const override;

private:
  Action NextActionInternal(const Board& board, size_t max_game_sideturns_remaining) const;
  std::string Usage() const;
  mutable std::shared_ptr<TurnManager> turn_manager_;
};

}} // namespace cifre::biplane
