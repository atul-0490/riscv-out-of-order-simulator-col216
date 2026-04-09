#include "ExecutionUnit.h"

ExecutionUnit::ExecutionUnit() = default;

ExecutionUnit::ExecutionUnit(UnitType unit_name, int unit_latency, int station_capacity)
    : name(unit_name), latency(unit_latency), rs_capacity(station_capacity) {
    rs.resize(rs_capacity);
}

bool ExecutionUnit::hasFreeRSEntry() const {
    for (const auto& e : rs) {
        if (!e.busy) { return true; } // return true if there is a free entry
    }
    return false;
}

bool ExecutionUnit::isReady(const RSEntry& e) const {   return e.busy && !e.issued && e.src1_ready && e.src2_ready; } // return true if the entry is ready

int ExecutionUnit::allocateRSEntry(const RSEntry& entry) {
    for (int i = 0; i < static_cast<int>(rs.size()); i++) {
        if (!rs[i].busy) { // if the entry is not busy 
            rs[i] = entry; // set the entry
            rs[i].busy = true; // set the busy flag
            rs[i].issued = false; // set the issued flag
            rs[i].src1_tag = entry.src1_tag; // set the source 1 tag
            rs[i].src2_tag = entry.src2_tag; // set the source 2 tag
            return i; // return the index
        }
    }
    return -1;
}

void ExecutionUnit::capture(int tag, int val) {
    for (auto& e : rs) {
        if (!e.busy) { continue; } // continue if the entry is not busy
        if (!e.src1_ready && e.src1_tag == tag) {
            e.src1_ready = true; // set the source 1 ready
            e.src1_val = val; // set the source 1 value
            e.src1_tag = -1; // set the source 1 tag to -1
        }
        if (!e.src2_ready && e.src2_tag == tag) { // if the source 2 is not ready and the tag is the same as the tag
            e.src2_ready = true; // set the source 2 ready
            e.src2_val = val; // set the source 2 value
            e.src2_tag = -1; // set the source 2 tag to -1
        }
    }
}

void ExecutionUnit::executeCycle() {
    std::vector<UnitPipelineEntry> next_pipeline;

    for (auto pe : pipeline) {
        pe.cycles_left--; // decrement the cycles left

        if (pe.cycles_left <= 0) { // if the cycle is finished
            if (pe.rs_index >= 0 && pe.rs_index < (int)rs.size() && rs[pe.rs_index].busy) {
                UnitResult r; // create a new result
                r.valid = true;
                r.tag = rs[pe.rs_index].rob_tag; // set the tag

                finished_results.push_back(r); // add to finished results
                rs[pe.rs_index] = RSEntry{}; // clear the entry
            }
        } else { next_pipeline.push_back(pe); } // add to next pipeline if not finished
    }

    pipeline.swap(next_pipeline);
    has_result = !finished_results.empty();
}
