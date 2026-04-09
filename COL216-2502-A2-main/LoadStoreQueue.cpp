#include "LoadStoreQueue.h"

LoadStoreQueue::LoadStoreQueue() = default;

LoadStoreQueue::LoadStoreQueue(int unit_latency, int station_capacity) : latency(unit_latency), rs_capacity(station_capacity) {
    entries.resize(rs_capacity); // resize the entries to the station capacity
    pipeline.reserve(rs_capacity); // reserve the pipeline to the station capacity
    finished_results.reserve(rs_capacity); // reserve the finished results to the station capacity
}

bool LoadStoreQueue::hasFreeEntry() const {
    for (const auto& e : entries) { if (!e.busy) { return true; } }// return true if there is a free entry
    return false;
}

int LoadStoreQueue::allocateEntry(const RSEntry& entry) {
    for (int i = 0; i < static_cast<int>(entries.size()); i++) {
        if (!entries[i].busy) { // if the entry is not busy
            entries[i] = entry;
            entries[i].busy = true; // set the busy flag
            entries[i].issued = false; // set the issued flag
            entries[i].src1_tag = entry.src1_tag; // set the source 1 tag
            entries[i].src2_tag = entry.src2_tag; // set the source 2 tag
            return i; // return the index
        }
    }
    return -1;
}

bool LoadStoreQueue::isReady(const RSEntry& e) const { return e.busy && !e.issued && e.src1_ready && e.src2_ready; }

void LoadStoreQueue::capture(int tag, int val) {
    for (auto& e : entries) {
        if (!e.busy) { continue; } // continue if the entry is not busy
        if (!e.src1_ready && e.src1_tag == tag) { // if the source 1 is not ready and the tag is the same as the tag   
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

void LoadStoreQueue::executeCycle(std::vector<int>& Memory) {
    std::vector<UnitPipelineEntry> next_pipeline;

    for (auto pe : pipeline) {
        pe.cycles_left--;

        if (pe.cycles_left <= 0) { // if the cycle is finished  
            if (pe.rs_index >= 0 && pe.rs_index < (int)entries.size() && entries[pe.rs_index].busy) { // if the entry is busy
                UnitResult r; // create a new result
                r.valid = true; // set the valid flag
                r.tag = entries[pe.rs_index].rob_tag; // set the tag

                finished_results.push_back(r); // add to finished results
                entries[pe.rs_index] = RSEntry{}; // clear the entry
            }
        } else { next_pipeline.push_back(pe); } // add to next pipeline if not finished
    }

    pipeline.swap(next_pipeline);
    has_result = !finished_results.empty();
}
