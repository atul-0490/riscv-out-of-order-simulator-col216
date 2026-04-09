#pragma once
#include <string>
#include <vector>

enum class OpCode { ADD, SUB, ADDI, MUL, DIV, REM, LW, SW, BEQ, BNE, BLT, BLE, J, SLT, SLTI, AND, OR, XOR, ANDI, ORI, XORI };
enum class UnitType { ADDER, MULTIPLIER, DIVIDER, LOADSTORE, BRANCH, LOGIC };

struct Instruction { // instruction struct
    OpCode op;
    int dest; // destination register
    int src1; // source register 1
    int src2; // source register 2
    int imm; // immediate value
    int pc; // program counter
};

struct ProcessorConfig { // processor config struct
    int num_regs = 32; // number of registers
    int rob_size = 64; // ROB size
    int mem_size = 1024; // memory size

    int logic_lat = 1; // logic latency
    int add_lat = 2; // adder latency
    int mul_lat = 4; // multiplier latency
    int div_lat = 5; // divider latency
    int mem_lat = 4; // memory latency

    int logic_rs_size = 4; // logic RS size 4
    int adder_rs_size = 4; // adder RS size 4   
    int mult_rs_size = 2; // multiplier RS size 2
    int div_rs_size = 2; // divider RS size 2
    int br_rs_size = 2; // branch RS size 2
    int lsq_rs_size = 32; // LSQ RS size 32
};

struct ROBEntry { // ROB entry struct
    bool valid = false; // valid flag
    bool ready = false; // ready flag
    bool has_exception = false; // has exception flag

    long long tag = -1; // tag
    long long seq = -1; // sequence number

    int dest = -1; // destination register
    bool writes_reg = false; // writes register flag
    bool writes_mem = false; // writes memory flag
    bool is_branch = false;
    bool is_jump = false; // is jump flag

    int value = 0;
    int store_addr = -1; // store address
    int store_data = 0; // store data   

    int predicted_next_pc = 0; // predicted next program counter
    int actual_next_pc = 0; // actual next program counter  
    bool branch_taken = false; // branch taken flag

    Instruction inst; // instruction
};

struct RSEntry { // RS entry struct
    bool busy = false; // busy flag 
    bool issued = false; // issued flag

    OpCode op = OpCode::ADD; // operation
    int imm = 0; // immediate value
    int pc = 0; // program counter

    long long rob_tag = -1; // ROB tag
    long long seq = -1; // sequence number

    bool src1_ready = true; // source 1 ready flag
    bool src2_ready = true; // source 2 ready flag
    int src1_val = 0; // source 1 value
    int src2_val = 0; // source 2 value
    long long src1_tag = -1; // source 1 tag
    long long src2_tag = -1; // source 2 tag
};

struct UnitPipelineEntry { // unit pipeline entry struct
    bool busy = false; // busy flag
    int cycles_left = 0; // cycles left
    int rs_index = -1; // RS index
};

struct UnitResult { // unit result struct
    bool valid = false; // valid flag   
    long long tag = -1; // tag
    int value = 0; // value
    bool has_exception = false; // has exception flag
    bool has_memory_data = false; // has memory data flag
    int memory_addr = -1; // memory address
    int store_data = 0; // store data
    bool has_branch_data = false; // has branch data flag
    bool branch_taken = false; // branch taken flag
    int branch_target = 0; // branch target
    int fallthrough = 0;
}; // unit result struct