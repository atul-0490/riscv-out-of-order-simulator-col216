#pragma once
#include <iostream>
#include <fstream>
#include <vector>
#include <iomanip>
#include <unordered_map>
#include "Basics.h"
#include "BranchPredictor.h"
#include "ExecutionUnit.h"
#include "LoadStoreQueue.h"

class Processor {
public:
    int pc;
    int clock_cycle;

    // pipeline registers

    std::vector<Instruction> inst_memory;

    // architectural state (do not change)
    std::vector<int> ARF; // regFile
    std::vector<int> Memory; // Memory
    bool exception = false; // exception bit

    // register alias table / reorder buffer
    std::vector<long long> RAT;
    std::vector<ROBEntry> ROB;
    int rob_head = 0;
    int rob_tail = 0;
    int rob_count = 0;
    long long next_tag = 1;
    long long next_seq = 1;
    std::unordered_map<long long, int> tag_to_rob_index;

    bool halted = false;
    bool flushed_this_cycle = false;
    bool has_fetch_latch = false;
    Instruction fetch_inst{};
    int fetch_predicted_next_pc = 0;

    int adder_index = -1;
    int mult_index = -1;
    int div_index = -1;
    int branch_index = -1;
    int logic_index = -1;

    ProcessorConfig config;

    std::vector<ExecutionUnit> units;
    LoadStoreQueue* lsq;
    BranchPredictor bp;

    Processor(ProcessorConfig& config);
    ~Processor();

    void loadProgram(const std::string& filename);

    void flush();

    void broadcastOnCDB();

    void stageFetch();

    void stageDecode();

    void stageExecuteAndBroadcast();

    void stageCommit();

    bool step();

    void dumpArchitecturalState();

private:
    static std::string trim(const std::string& s);
    static std::string stripComments(const std::string& s);
    static std::vector<std::string> splitComma(const std::string& s);
    static int parseReg(const std::string& token);
    static bool isIntegerToken(const std::string& t);
    static int parseImmOrLabel(const std::string& t,
                               const std::unordered_map<std::string, int>& code_labels,
                               const std::unordered_map<std::string, int>& mem_labels,
                               int current_pc,
                               bool relative_for_code_labels);

    Instruction parseInstruction(const std::string& line,
                                 int current_pc,
                                 const std::unordered_map<std::string, int>& code_labels,
                                 const std::unordered_map<std::string, int>& mem_labels);

    static bool isConditionalBranch(OpCode op);
    static bool writesToRegister(OpCode op);
    static bool isUnaryImmediate(OpCode op);
    int getUnitIndex(OpCode op) const;

    void bindSource(int reg, bool& ready, int& value, long long& tag);
    static bool isOverflow32(long long x);
    static long long evalSeq(const RSEntry& a, const RSEntry& b);

    void issueOldestReadyToPipeline(ExecutionUnit& u);
    UnitResult computeUnitResult(UnitType unit_name, const RSEntry& e);
    void executeLSQCycle();
};