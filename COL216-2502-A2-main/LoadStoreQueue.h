#pragma once
#include <iostream>
#include <vector>
#include <string>
#include "Basics.h"

class LoadStoreQueue {
public:
    // LSQ reservation station
    int latency;
    int rs_capacity = 0;

    std::vector<RSEntry> entries;
    std::vector<UnitPipelineEntry> pipeline;
    std::vector<UnitResult> finished_results;
    
    bool has_result = false; // result flag
    bool has_exception = false; // exception flag
    int store_data = 0;

    LoadStoreQueue();
    LoadStoreQueue(int unit_latency, int station_capacity); 

    bool hasFreeEntry() const;
    int allocateEntry(const RSEntry& entry);
    bool isReady(const RSEntry& e) const;
    
    void capture(int tag, int val);
    void executeCycle(std::vector<int>& Memory);
};