// Copyright 2026, David Goodwin. All rights reserved.

#include <cassert>
#include <tuple>
#include "biplane_shared.h"
#include "cifre_std.h"

namespace cifre { namespace biplane {

//
// Normalization
//
bool
HasNSEWNormalization(AbsoluteOrientation orientation)
{
  return ((orientation == AbsoluteOrientation::NORTH) ||
          (orientation == AbsoluteOrientation::SOUTH) ||
          (orientation == AbsoluteOrientation::EAST) ||
          (orientation == AbsoluteOrientation::WEST));
}

void
AbsolutePositionToRelative(
  const MatrixCoordinate& center_pos, const AbsoluteOrientation& center_orient,
  MatrixCoordinate& pos, AbsoluteOrientation& orient)
{
  const MatrixCoordinate pos_delta = pos - center_pos;

  // Adjust 'pos'ition and 'orient'ation as required to normalize
  // center.
  switch (center_orient) {
  case AbsoluteOrientation::NORTH:
  case AbsoluteOrientation::NORTH_EAST:
    pos = pos_delta;
    // orient has no change
    break;

  case AbsoluteOrientation::WEST:
  case AbsoluteOrientation::NORTH_WEST:
    // Rotate 90 degrees clockwise.
    pos = MatrixCoordinate(-pos_delta.Column(), pos_delta.Row());
    orient = IndexToAbsoluteOrientation(int64_t(orient) + 2);  // 2 == 90 degrees
    break;

  case AbsoluteOrientation::SOUTH:
  case AbsoluteOrientation::SOUTH_WEST:
    // Rotate 180 degrees clockwise.
    pos = -pos_delta;
    orient = IndexToAbsoluteOrientation(int64_t(orient) + 4);  // 4 == 180 degrees
    break;
  case AbsoluteOrientation::EAST:
  case AbsoluteOrientation::SOUTH_EAST:
    // Rotate 270 degrees clockwise.
    pos = MatrixCoordinate(pos_delta.Column(), -pos_delta.Row());
    orient = IndexToAbsoluteOrientation(int64_t(orient) + 6);  // 6 == 270 degrees
    break;
  }
}

void
RelativePositionToAbsolute(
  const MatrixCoordinate& center_pos, const AbsoluteOrientation& center_orient,
  MatrixCoordinate& pos, AbsoluteOrientation& orient)
{
  switch (center_orient) {
  case AbsoluteOrientation::NORTH:
  case AbsoluteOrientation::NORTH_EAST:
    break;

  case AbsoluteOrientation::EAST:
  case AbsoluteOrientation::SOUTH_EAST:
    // Rotate 90 degrees clockwise.
    pos = MatrixCoordinate(-pos.Column(), pos.Row());
    orient = IndexToAbsoluteOrientation(int64_t(orient) + 2);  // 2 == 90 degrees
    break;

  case AbsoluteOrientation::SOUTH:
  case AbsoluteOrientation::SOUTH_WEST:
    // Rotate 180 degrees clockwise.
    pos = -pos;
    orient = IndexToAbsoluteOrientation(int64_t(orient) + 4);  // 4 == 180 degrees
    break;
  case AbsoluteOrientation::WEST:
  case AbsoluteOrientation::NORTH_WEST:
    // Rotate 270 degrees clockwise.
    pos = MatrixCoordinate(pos.Column(), -pos.Row());
    orient = IndexToAbsoluteOrientation(int64_t(orient) + 6);  // 6 == 270 degrees
    break;
  }

  pos += center_pos;
}

//
// Orientations
//
AbsoluteOrientation
IndexToAbsoluteOrientation(int64_t idx)
{
  while (idx < 0) {
    idx += ABSOLUTE_ORIENTATION_COUNT;
  }

  return AbsoluteOrientation(idx % ABSOLUTE_ORIENTATION_COUNT);
}

std::string
AbsoluteOrientationToString(AbsoluteOrientation o)
{
  switch (o) {
  case AbsoluteOrientation::NORTH:      return "NORTH";
  case AbsoluteOrientation::NORTH_EAST: return "NORTH-EAST";
  case AbsoluteOrientation::EAST:       return "EAST";
  case AbsoluteOrientation::SOUTH_EAST: return "SOUTH-EAST";
  case AbsoluteOrientation::SOUTH:      return "SOUTH";
  case AbsoluteOrientation::SOUTH_WEST: return "SOUTH-WEST";
  case AbsoluteOrientation::WEST:       return "WEST";
  case AbsoluteOrientation::NORTH_WEST: return "NORTH-WEST";
  }

  // unreachable
  return "<unknown>";
}

std::string
AbsoluteOrientationToShortString(AbsoluteOrientation o)
{
  switch (o) {
  case AbsoluteOrientation::NORTH:      return "N";
  case AbsoluteOrientation::NORTH_EAST: return "NE";
  case AbsoluteOrientation::EAST:       return "E";
  case AbsoluteOrientation::SOUTH_EAST: return "SE";
  case AbsoluteOrientation::SOUTH:      return "S";
  case AbsoluteOrientation::SOUTH_WEST: return "SW";
  case AbsoluteOrientation::WEST:       return "W";
  case AbsoluteOrientation::NORTH_WEST: return "NW";
  }

  // unreachable
  return "<unknown>";
}

//
// Actions
//

// For each absolute or relative orientation, the position delta for a
// single 3:2 grid step in that direction.
constexpr cifre::array<MatrixCoordinate, cifre::biplane::ABSOLUTE_ORIENTATION_COUNT> unit_vectors_ {
  //              [y, x]
  MatrixCoordinate(ACTION_STEP_STRAIGHT, 0),                       // N / F
  MatrixCoordinate(ACTION_STEP_DIAGONAL, ACTION_STEP_DIAGONAL),    // NE / FR
  MatrixCoordinate(0, ACTION_STEP_STRAIGHT),                       // E / R
  MatrixCoordinate(-ACTION_STEP_DIAGONAL, ACTION_STEP_DIAGONAL),   // SE / BR
  MatrixCoordinate(-ACTION_STEP_STRAIGHT, 0),                      // S / B
  MatrixCoordinate(-ACTION_STEP_DIAGONAL, -ACTION_STEP_DIAGONAL),  // SW / BL
  MatrixCoordinate(0, -ACTION_STEP_STRAIGHT),                      // W / L
  MatrixCoordinate(ACTION_STEP_DIAGONAL, -ACTION_STEP_DIAGONAL)    // NW / FL
};

enum RelativeStep : uint8_t {
  F, FR, R, BR, B, BL, L, FL
};

// The information for each action.
struct BiplaneActionInfo {
  static constexpr size_t MAX_STEPS_PER_ACTION = 3;
  const uint64_t aid;
  const std::string_view name;
  const size_t step_count;
  const std::array<RelativeStep, MAX_STEPS_PER_ACTION> steps;
  const int64_t orientation_delta;
  const size_t next_valid_action_count;
  const std::array<uint64_t, TOTAL_ACTIONID_COUNT> next_valid_actions;
  const std::array<bool, ACTION_RESTRICTION_COUNT> restrictions;
};

constexpr cifre::array<BiplaneActionInfo, TOTAL_ACTIONID_COUNT> action_info_ {{
  // === Debug actions ===
  //BiplaneActionInfo { 0, "0", 0, {F, F, F},  0, 4, { 0, 1, 2, 3} },
  //BiplaneActionInfo { 1, "F", 1, {F, F, F},  0, 4, { 0, 1, 2, 3} },
  //BiplaneActionInfo { 2, "L", 0, {F, F, F}, -1, 4, { 0, 1, 2, 3} },
  //BiplaneActionInfo { 3, "R", 0, {F, F, F}, +1, 4, { 0, 1, 2, 3} },
  // === Actions ===
  BiplaneActionInfo { ACTION_CONTINUE_90_L, "CONTINUE-90-L", 2, { FL, L, F }, -2,
    1, { ACTION_STRAIGHT }, { true, false, true } },
  BiplaneActionInfo { ACTION_CONTINUE_45_L, "CONTINUE-45-L", 1, { FL, F, F }, -1,
    1, { ACTION_STRAIGHT }, { true, false, true } },
  BiplaneActionInfo { ACTION_BANK_45_L,     "BANK-45-L",     1, { FL, F, F }, -1,
    3, { ACTION_STRAIGHT, ACTION_CONTINUE_45_L, ACTION_CONTINUE_90_L },
    { false, false, true } },
  BiplaneActionInfo { ACTION_FLAT_45_L,     "FLAT-45-L",     1, { FL, F, F }, -1,
    5, { ACTION_BANK_45_L, ACTION_FLAT_45_L, ACTION_STRAIGHT, ACTION_FLAT_45_R, ACTION_BANK_45_R },
    { false, false, false } },
  BiplaneActionInfo { ACTION_STRAIGHT,      "STRAIGHT",      1, { F,  F, F },  0,
    5, { ACTION_BANK_45_L, ACTION_FLAT_45_L, ACTION_STRAIGHT, ACTION_FLAT_45_R, ACTION_BANK_45_R },
    { false, false, false } },
  BiplaneActionInfo { ACTION_FLAT_45_R,     "FLAT-45-R",     1, { FR, F, F },  1,
    5, { ACTION_BANK_45_L, ACTION_FLAT_45_L, ACTION_STRAIGHT, ACTION_FLAT_45_R, ACTION_BANK_45_R },
    { false, false, false } },
  BiplaneActionInfo { ACTION_BANK_45_R,     "BANK-45-R",     1, { FR, F, F },  1,
    3, { ACTION_STRAIGHT, ACTION_CONTINUE_45_R, ACTION_CONTINUE_90_R },
    { true, false, false } },
  BiplaneActionInfo { ACTION_CONTINUE_45_R, "CONTINUE-45-R", 1, { FR, F, F },  1,
    1, { ACTION_STRAIGHT }, { true, false, true } },
  BiplaneActionInfo { ACTION_CONTINUE_90_R, "CONTINUE-90-R", 2, { FR, R, F },  2,
    1, { ACTION_STRAIGHT }, { true, false, true } }
}};

struct BiplaneActionOutcome {
  MatrixCoordinate position_delta;
  AbsoluteOrientation new_orientation;
};

using BiplaneActionOutcomeForOrientation =
  cifre::array<cifre::array<BiplaneActionOutcome, TOTAL_ACTIONID_COUNT>,
               ABSOLUTE_ORIENTATION_COUNT>;

constexpr BiplaneActionOutcomeForOrientation init_action_outcomes_()
{
  BiplaneActionOutcomeForOrientation outcomes { };
  for (size_t oidx = 0; oidx < ABSOLUTE_ORIENTATION_COUNT; ++oidx) {
    for (size_t aid = 0; aid < TOTAL_ACTIONID_COUNT; ++aid) {
      const auto& ainfo = action_info_[aid];
      assert(ainfo.aid == aid);
      MatrixCoordinate position_delta(0, 0);
      for (size_t sidx = 0; sidx < ainfo.step_count; ++sidx) {
        const size_t step_abs_dir =
          (oidx + ainfo.steps[sidx] + ABSOLUTE_ORIENTATION_COUNT) % ABSOLUTE_ORIENTATION_COUNT;
        position_delta += unit_vectors_[step_abs_dir];
      }

      const AbsoluteOrientation new_orientation =
        AbsoluteOrientation((oidx + ainfo.orientation_delta + ABSOLUTE_ORIENTATION_COUNT) %
                            ABSOLUTE_ORIENTATION_COUNT);
      outcomes[oidx][aid] =
        BiplaneActionOutcome { position_delta, new_orientation };
    }
  }

  return outcomes;
}

// For each action and active player orientation calculate the
// position delta and new orientation. This is done using the
// constexpr information above so it is all performed at compile time.
constexpr BiplaneActionOutcomeForOrientation action_outcome_from_orientation_ = init_action_outcomes_();

// Compile-time sanity checking for action outcome calculations.
static_assert(
  action_outcome_from_orientation_[
    size_t(AbsoluteOrientation::NORTH)][ACTION_CONTINUE_90_L].position_delta == MatrixCoordinate(2, -5));
static_assert(
  action_outcome_from_orientation_[
    size_t(AbsoluteOrientation::NORTH)][ACTION_CONTINUE_90_L].new_orientation == AbsoluteOrientation::WEST);
static_assert(
  action_outcome_from_orientation_[
    size_t(AbsoluteOrientation::NORTH_WEST)][ACTION_CONTINUE_90_L].position_delta == MatrixCoordinate(-2, -5));
static_assert(
  action_outcome_from_orientation_[
    size_t(AbsoluteOrientation::NORTH_WEST)][ACTION_CONTINUE_90_L].new_orientation == AbsoluteOrientation::SOUTH_WEST);


std::string
ActionIdToString(uint64_t aid)
{
  assert(aid < TOTAL_ACTIONID_COUNT);
  return std::string(action_info_[aid].name);
}

uint64_t
StringToActionId(const std::string& str)
{
  for (size_t idx = 0; idx < action_info_.size(); ++idx) {
    if (str == action_info_[idx].name) {
      return idx;
    }
  }

  return TOTAL_ACTIONID_COUNT;
}

void
ActionIdToAbsoluteOutcome(
  const uint64_t aid, const AbsoluteOrientation orientation,
  MatrixCoordinate& position_delta, AbsoluteOrientation& new_orientation)
{
  assert(aid < TOTAL_ACTIONID_COUNT);
  const auto& outcome = action_outcome_from_orientation_[size_t(orientation)][aid];
  position_delta = outcome.position_delta;
  new_orientation = outcome.new_orientation;
}

const std::array<uint64_t, TOTAL_ACTIONID_COUNT>&
ActionIdToValidNextActionIds(uint64_t aid, size_t& count)
{
  assert(aid < TOTAL_ACTIONID_COUNT);
  count = action_info_[aid].next_valid_action_count;
  return action_info_[aid].next_valid_actions;
}

std::string
ActionRestrictionToString(ActionRestriction ar)
{
  switch (ar) {
  case ActionRestriction::LEFT:      return "LEFT";
  case ActionRestriction::STRAIGHT:  return "STRAIGHT";
  case ActionRestriction::RIGHT:     return "RIGHT";
  }

  // unreachable
  return "<unknown>";
}

const std::array<bool, ACTION_RESTRICTION_COUNT>&
ActionIdToRestrictions(const uint64_t aid)
{
  assert(aid < TOTAL_ACTIONID_COUNT);
  return action_info_[aid].restrictions;
}

}} // namespace cifre::biplane
