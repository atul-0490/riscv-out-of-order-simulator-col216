#pragma once
#include <iostream>
#include <vector>
#include <string>
#include "Basics.h"

class ExecutionUnit {
public:
    // per-unit reservation station
    UnitType name;
    int latency;
    int rs_capacity = 0;

    std::vector<RSEntry> rs;
    std::vector<UnitPipelineEntry> pipeline;
    std::vector<UnitResult> finished_results;
    
    bool has_result = false; // result flag
    bool has_exception = false; // exception flag

    ExecutionUnit();
    ExecutionUnit(UnitType unit_name, int unit_latency, int station_capacity);

    bool hasFreeRSEntry() const;
    int allocateRSEntry(const RSEntry& entry);

    bool isReady(const RSEntry& e) const;
    
    void capture(int tag, int val);
    void executeCycle();
};