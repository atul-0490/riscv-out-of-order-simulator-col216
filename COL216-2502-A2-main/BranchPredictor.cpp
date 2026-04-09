#include "BranchPredictor.h"

int BranchPredictor::predict(int current_pc, int imm, OpCode op) {
    if (op == OpCode::J) { return current_pc + imm; } // if the operation is a jump, return the current pc plus the immediate

    int state = 0;
    auto it = state_by_pc.find(current_pc); // find the current pc in the map
    if (it == state_by_pc.end()) { state_by_pc[current_pc] = 0; } // if the current pc is not in the map, add it with a state of 0
    else { state = it->second; } // if the current pc is in the map, set the state

    bool predict_taken = (state <= 1); // if the state is less than or equal to 1, predict taken
    return predict_taken ? (current_pc + imm) : (current_pc + 1); // if the state is less than or equal to 1, return the current pc plus the immediate, otherwise return the current pc plus 1
}

void BranchPredictor::update(int pc, int actual_target, bool taken, bool was_correct) {
    (void)actual_target; // unused parameter

    total_branches++; // increment the total branches
    if (was_correct) correct_predictions++; // increment the correct predictions

    int state = 0;
    auto it = state_by_pc.find(pc); // find the pc in the map
    if (it == state_by_pc.end()) { state_by_pc[pc] = 0; } // if the pc is not in the map, add it with a state of 0
    else { state = it->second; } // if the pc is in the map, set the state

    if (taken) state = std::max(0, state - 1); // if the branch is taken, set the state to the maximum of 0 and the state minus 1
    else state = std::min(3, state + 1); // if the branch is not taken, set the state to the minimum of 3 and the state plus 1

    state_by_pc[pc] = state; // set the state for the pc
}
