// Copyright 2026, David Goodwin. All rights reserved.

#include <cstdint>
#include <filesystem>
#include <getopt.h>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "cifre_game.h"
#include "biplane_board.h"
#include "biplane_player.h"
#include "common_error.h"
#include "common_util.h"

namespace cifre { namespace biplane {

static const size_t DEFAULT_MAX_TURNS_PER_GAME = 64;

//
// Biplane
//
class Biplane : public cifre::Game {
public:
  // Construct an biplane game.
  Biplane();

  // See cifre::Game
  const std::string& Name() const override {
    static std::string n("Biplane"); return n; }

  // See cifre::Game
  const std::string& ExecutableName() const override {
    static std::string n("biplane"); return n; }

  // See cifre::Game
  std::vector<cifre::GameOption> CustomGameOptions() const override;

  // See cifre::Game
  bool ParseCustomOption(const GameOption& opt, const std::string& arg_str) override;

  // See cifre::Game
  cifre::AlphaZeroSettings DefaultAlphaZeroSettings(
    bool training, bool az_vs_az) const override;

  // See cifre::Game
  std::vector<Player*> CreatePlayers(
    size_t player_count,
    const std::vector<Player::Kind>& kinds, const std::vector<size_t>& ids,
    const std::vector<std::string>& names,
    const std::vector<std::shared_ptr<Algo>>& algos) const override;

  // See cifre::Game
  StateUniqueConstPtr CreateInitialState(
    const std::vector<Player*>& players, size_t starting_player_idx) const override;

private:
  GameOption::OptionId OPTION_GAME_SHAPE;
  GameOption::OptionId OPTION_MAX_TURNS_PER_GAME;
  GameOption::OptionId OPTION_SCENARIO;

  cifre::MatrixSize game_shape_;
  size_t game_max_distance_;
  BiplaneScenario scenario_;
};

Biplane::Biplane() :
  cifre::Game(), game_max_distance_(DEFAULT_MAX_DISTANCE), scenario_(BiplaneScenario::RANDOM)
{
  cifre::GameOption::OptionId custom_id = cifre::Game::FirstCustomOptionId;
  OPTION_GAME_SHAPE = custom_id++;
  OPTION_MAX_TURNS_PER_GAME = custom_id++;
  OPTION_SCENARIO = custom_id++;

  // Set game-dependent options that are declared in cifre::Game
  max_turns_per_game_ = DEFAULT_MAX_TURNS_PER_GAME;
}

std::vector<cifre::GameOption>
Biplane::CustomGameOptions() const
{
  std::vector<cifre::GameOption> custom;
  custom = {
    {OPTION_GAME_SHAPE, "game-shape", GameOption::ArgInt,
     "Maximum distance, in 3:2 grid steps, that pieces can be separated and remain on the " +
     Name() + " board."},
    {OPTION_MAX_TURNS_PER_GAME, "max-turns-per-game", GameOption::ArgInt,
     "Maximum number of turns allowed per game. One turn consists of each "
     "player having a chance to move."},
    {OPTION_SCENARIO, "scenario", GameOption::ArgStr,
     "Scenario to play, default is RANDOM."}};

  return custom;
}

bool
Biplane::ParseCustomOption(const GameOption& opt, const std::string& arg_str)
{
  if (opt.Id() == OPTION_GAME_SHAPE) {
    // game_shape must parse as a single value (which becomes a square
    // MatrixSize).
    game_shape_ = cifre::MatrixSize(arg_str);
    GameCheckTrueMsg(game_shape_.RowCount() == game_shape_.ColumnCount(),
                     Name() + " board max-distance must be specified as --game-shape=<dist>");
    GameCheckTrueMsg(game_shape_.RowCount() >= MIN_MAX_DISTANCE,
                     Name() + " board max-distance specified with --game-shape must be >= " +
                     std::to_string(MIN_MAX_DISTANCE));
    GameCheckTrueMsg(game_shape_.RowCount() <= MAX_MAX_DISTANCE,
                     Name() + " board max-distance specified with --game-shape must be <= " +
                     std::to_string(MAX_MAX_DISTANCE));
    game_max_distance_ = game_shape_.RowCount();
  }
  else if (opt.Id() == OPTION_MAX_TURNS_PER_GAME) {
    max_turns_per_game_ = cifre::GameOption::ParseUnsigned(opt, arg_str, 1 /* min */);
  }
  else if (opt.Id() == OPTION_SCENARIO) {
    scenario_ = StringToBiplaneScenario(arg_str);
    GameCheckTrueMsg(scenario_ != BIPLANE_SCENARIO_UNKNOWN,
                     Name() + " board scenario unknown: " + arg_str);
  }
  else {
    return false;
  }

  return true;
}

cifre::AlphaZeroSettings
Biplane::DefaultAlphaZeroSettings(bool training, bool az_vs_az) const
{
  cifre::AlphaZeroSettings settings;
  settings.training_ = training;

  settings.search_count_ = 500;
  settings.max_search_depth_ = 64;
  settings.cpuct_ = 10.0;

  // If 'training' then using MCTS to self-play and so want to use
  // both dirichlet and weighted-random action. If two alphazero
  // players are playing each other ('az_vs_az') then no dirichlet but
  // still use weighted-random action or else every game will be
  // identical. Otherwise no dirichlet and choose the best move.
  if (training) {
    settings.next_action_kind_ =
      cifre::AlphaZeroSettings::NextActionKind::RANDOM_VISIT_WEIGHTED;
    settings.dirichlet_alpha_ = 10.0 / 64.0;
    settings.dirichlet_ratio_ = 0.25;
  }
  else if (az_vs_az) {
    settings.next_action_kind_ =
      cifre::AlphaZeroSettings::NextActionKind::RANDOM_VISIT_WEIGHTED_90;
    settings.dirichlet_alpha_ = 0.0; // disabled
  }
  else { // AZ vs non-AZ opponent
    settings.next_action_kind_ =
      cifre::AlphaZeroSettings::NextActionKind::MAX_VISITED;
    settings.dirichlet_alpha_ = 0.0; // disabled
  }

  return settings;
}

std::vector<Player*>
Biplane::CreatePlayers(
  size_t player_count,
  const std::vector<Player::Kind>& kinds, const std::vector<size_t>& ids,
  const std::vector<std::string>& names,
  const std::vector<std::shared_ptr<Algo>>& algos) const
{
  assert(player_count == kinds.size());
  assert(player_count == ids.size());
  assert(player_count == names.size());
  assert(player_count == algos.size());

  // Create the manager that is shared across all players.
  auto tm = std::make_shared<TurnManager>(logger_, train_);

  std::vector<cifre::Player*> players;
  for (size_t pid = 0; pid < player_count; ++pid) {
    switch (kinds[pid]) {
    case Player::Kind::UNKNOWN:
      players.push_back(nullptr);
      break;
    case Player::Kind::HUMAN:
      players.push_back(
        new HumanPlayer(logger_, ids[pid], names[pid], algos[pid], tm));
      break;
    case Player::Kind::ALGO:
      assert(algos[pid] != nullptr);
      players.push_back(
        new AlgoPlayer(logger_, ids[pid], names[pid], algos[pid], tm));
      break;
    }
  }

  return players;
}

StateUniqueConstPtr
Biplane::CreateInitialState(
  const std::vector<Player*>& players, size_t starting_player_idx) const
{
  return StateUniquePtr(
    new Board(
      logger_, game_max_distance_, players, starting_player_idx,
      scenario_, std::pmr::new_delete_resource()),
    StateDeleterNewDelete<Board>());
}

}} // namespace cifre::biplane

int
main(int argc, char **argv)
{
  cifre::biplane::Biplane game;
  game.Initialize(argc, argv);
  game.Play();

  return 0;
}
