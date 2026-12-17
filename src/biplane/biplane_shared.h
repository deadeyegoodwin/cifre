// Copyright 2026, David Goodwin. All rights reserved.
#pragma once

#include <cstdint>
#include <string>

#include "cifre_vec.h"

//
// Shared functions between cifre/biplane and ayrstrx/godot. These
// must be kept in sync with the corresponding functions in shared.gd.
//

namespace cifre { namespace biplane {

//
// AbsoluteOrientation
//
enum class AbsoluteOrientation {
  NORTH = 0,
  NORTH_EAST,
  EAST,
  SOUTH_EAST,
  SOUTH,
  SOUTH_WEST,
  WEST,
  NORTH_WEST
};
constexpr size_t ABSOLUTE_ORIENTATION_COUNT = 8;

// Convert an integer index to the corresponding
// AbsoluteOrientation. 'idx' may be any integer value and is
// evaluated modulo ABSOLUTE_ORIENTATION_COUNT.
AbsoluteOrientation IndexToAbsoluteOrientation(int64_t idx);

// Return the string representation of an absolute orientation.
std::string AbsoluteOrientationToString(AbsoluteOrientation o);
std::string AbsoluteOrientationToShortString(AbsoluteOrientation o);

//
// Actions
//

// 3:2 grid sizing.
constexpr size_t ACTION_STEP_STRAIGHT = 3;
constexpr size_t ACTION_STEP_DIAGONAL = 2;

// ActionRestriction
//
// Restriction on set of valid actions. For example, LEFT, indicates
// that left-turning actions are restricted/not-allowed.
enum class ActionRestriction {
  LEFT = 0,
  STRAIGHT = 1,
  RIGHT = 2
};

constexpr size_t ACTION_RESTRICTION_COUNT = 3;

// Return string representation of an action restriction.
std::string ActionRestrictionToString(ActionRestriction ar);

// Action IDs.
constexpr uint64_t ACTION_CONTINUE_90_L = 0;
constexpr uint64_t ACTION_CONTINUE_45_L = 1;
constexpr uint64_t ACTION_BANK_45_L = 2;
constexpr uint64_t ACTION_FLAT_45_L = 3;
constexpr uint64_t ACTION_STRAIGHT = 4;
constexpr uint64_t ACTION_FLAT_45_R = 5;
constexpr uint64_t ACTION_BANK_45_R = 6;
constexpr uint64_t ACTION_CONTINUE_45_R = 7;
constexpr uint64_t ACTION_CONTINUE_90_R = 8;

constexpr size_t TOTAL_ACTIONID_COUNT = 9;

// Return string representation of an action-id.
std::string ActionIdToString(uint64_t aid);

// Return action-id corresponding to a string. Returns
// TOTAL_ACTIONID_COUNT if 'str' is not a known action.
uint64_t StringToActionId(const std::string& str);

// Return the absolute position delta and new absolute orientation for
// an piece facing 'orientation' and performing action 'aid'.
void ActionIdToAbsoluteOutcome(
  const uint64_t aid, const AbsoluteOrientation orientation,
  MatrixCoordinate& position_delta, AbsoluteOrientation& new_orientation);

// Return the array of action-IDs that are valid for the turn after
// action 'aid' is selected. In 'count' return the number of valid
// action-IDs returned.
const std::array<uint64_t, TOTAL_ACTIONID_COUNT>&
ActionIdToValidNextActionIds(uint64_t aid, size_t& count);

// Return true/false indicating, for each action restriction, if that
// restriction applies to action 'aid'.
const std::array<bool, ACTION_RESTRICTION_COUNT>&
ActionIdToRestrictions(const uint64_t aid);

//
// Normalization
//
bool HasNSEWNormalization(AbsoluteOrientation orientation);
void RelativePositionToAbsolute(
  const MatrixCoordinate& center_pos, const AbsoluteOrientation& center_orient,
  MatrixCoordinate& pos, AbsoluteOrientation& orient);
void AbsolutePositionToRelative(
  const MatrixCoordinate& center_pos, const AbsoluteOrientation& center_orient,
  MatrixCoordinate& pos, AbsoluteOrientation& orient);

}} // namespace cifre::biplane
