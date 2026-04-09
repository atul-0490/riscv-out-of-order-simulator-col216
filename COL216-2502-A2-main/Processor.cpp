#include "Processor.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

Processor::Processor(ProcessorConfig& cfg) : config(cfg) {
    pc = 0; // program counter 
    clock_cycle = 0; // clock cycle     
    ARF.resize(config.num_regs, 0); // register file
    Memory.resize(config.mem_size, 0); // memory
    RAT.resize(config.num_regs, -1); // register address table
    ROB.resize(config.rob_size); // reorder buffer

    units.emplace_back(UnitType::ADDER, config.add_lat, config.adder_rs_size); // adder
    adder_index = 0; // adder index
    units.emplace_back(UnitType::MULTIPLIER, config.mul_lat, config.mult_rs_size); // multiplier
    mult_index = 1; // multiplier index
    units.emplace_back(UnitType::DIVIDER, config.div_lat, config.div_rs_size); // divider
    div_index = 2; // divider index
    units.emplace_back(UnitType::BRANCH, 1, config.br_rs_size); // branch
    branch_index = 3; // branch index
    units.emplace_back(UnitType::LOGIC, config.logic_lat, config.logic_rs_size); // logic
    logic_index = 4; // logic index

    lsq = new LoadStoreQueue(config.mem_lat, config.lsq_rs_size); // load store queue
}

Processor::~Processor() {
    delete lsq; // delete the load store queue
}

void Processor::loadProgram(const std::string& filename) {
    std::ifstream file(filename);
    if (!file.is_open()) { throw std::runtime_error("Cannot open program file"); } // throw an error if the file cannot be opened

    inst_memory.clear(); // clear the instruction memory
    std::fill(Memory.begin(), Memory.end(), 0); // fill the memory with 0
    std::fill(ARF.begin(), ARF.end(), 0); // fill the register file with 0
    std::fill(RAT.begin(), RAT.end(), -1); // fill the register address table with -1
    for (auto& re : ROB) re = ROBEntry{}; // fill the reorder buffer with ROB entries
    rob_head = 0; // reorder buffer head
    rob_tail = 0; // reorder buffer tail
    rob_count = 0; // reorder buffer count
    tag_to_rob_index.clear(); // clear the tag to reorder buffer index
    next_tag = 1; // next tag
    next_seq = 1; // next sequence number
    has_fetch_latch = false;
    flushed_this_cycle = false;
    halted = false;
    exception = false;
    pc = 0; // program counter
    clock_cycle = 0; // clock cycle

    std::vector<std::string> lines; // lines of code
    std::string line;
    while (std::getline(file, line)) { lines.push_back(line); } // add the line to the lines of code

    std::unordered_map<std::string, int> memory_labels; // memory labels
    std::unordered_map<std::string, int> code_labels; // code labels
    std::vector<std::pair<int, std::string>> raw_program;
    int mem_cursor = 0; // memory cursor
    int inst_pc = 0; // instruction program counter

    for (const std::string& raw : lines) {
        std::string cleaned = stripComments(raw); // strip the comments from the line
        cleaned = trim(cleaned); // trim the cleaned line
        if (cleaned.empty()) { continue; } // continue if the cleaned line is empty

        std::size_t colon_pos = cleaned.find(':'); // find the colon in the cleaned line
        if (colon_pos != std::string::npos) { // if the colon is found
            std::string label = trim(cleaned.substr(0, colon_pos)); // trim the label
            std::string rest = trim(cleaned.substr(colon_pos + 1)); // trim the rest of the line

            if (!label.empty() && label[0] == '.') { // if the label is not empty and the first character is a dot
                std::string bare = label.substr(1);
                memory_labels[label] = mem_cursor; // add the label to the memory labels
                if (!bare.empty()) { memory_labels[bare] = mem_cursor; } // add the bare label to the memory labels
                if (!rest.empty()) { // if the rest of the line is not empty
                    std::istringstream iss(rest);
                    std::string tok;
                    while (iss >> tok) {
                        int v = std::stoi(tok);
                        if (mem_cursor >= 0 && mem_cursor < static_cast<int>(Memory.size())) {
                            Memory[mem_cursor] = v;
                        }
                        mem_cursor++;
                    }
                }
                continue;
            }

            code_labels[label] = inst_pc; // add the label to the code labels
            if (rest.empty()) { continue; } // continue if the rest of the line is empty
            raw_program.push_back({inst_pc, rest}); // add the rest of the line to the raw program
            inst_pc++; // increment the instruction program counter
            continue;
        }
        raw_program.push_back({inst_pc, cleaned}); // add the cleaned line to the raw program
        inst_pc++; // increment the instruction program counter
    }

    for (const auto& p : raw_program) { // for each raw program
        Instruction inst = parseInstruction(p.second, p.first, code_labels, memory_labels); // parse the instruction
        inst_memory.push_back(inst); // add the instruction to the instruction memory
    }
}

void Processor::flush() {
    has_fetch_latch = false;

    for (auto& u : units) {
        for (auto& e : u.rs) { e = RSEntry{}; }
        u.pipeline.clear();
        u.finished_results.clear();
        u.has_result = false;
        u.has_exception = false;
    }

    lsq->entries.clear();
    lsq->entries.resize(lsq->rs_capacity);
    lsq->store_data = 0;
    lsq->pipeline.clear();
    lsq->finished_results.clear();
    lsq->has_result = false;
    lsq->has_exception = false;

    for (auto& re : ROB) { re = ROBEntry{}; } // clear the reorder buffer
    rob_head = 0; // clear the reorder buffer head
    rob_tail = 0; // clear the reorder buffer tail
    rob_count = 0; // clear the reorder buffer count
    tag_to_rob_index.clear(); // clear the tag to reorder buffer index

    std::fill(RAT.begin(), RAT.end(), -1);
}

void Processor::broadcastOnCDB() {
    std::vector<UnitResult> broadcasts;
    for (auto& u : units) {
        for (const auto& r : u.finished_results) { if (r.valid) { broadcasts.push_back(r); } }
        u.finished_results.clear();
        u.has_result = false;
        u.has_exception = false;
    }

    for (const auto& r : lsq->finished_results) { if (r.valid) { broadcasts.push_back(r); } }
    lsq->finished_results.clear();
    lsq->has_result = false;
    lsq->has_exception = false;

    for (const auto& b : broadcasts) {
        auto it = tag_to_rob_index.find(b.tag); // find the tag in the tag to reorder buffer index
        if (it != tag_to_rob_index.end()) {
            ROBEntry& re = ROB[it->second]; // get the reorder buffer entry by the tag index 
            if (re.valid) { // if the reorder buffer entry is valid
                re.ready = true;
                re.has_exception = b.has_exception; // set the has exception flag
                if (re.writes_reg) { re.value = b.value; } // set the value if the reorder buffer entry writes to a register
                if (re.writes_mem) { re.store_addr = b.memory_addr; re.store_data = b.store_data; } // set the store address and data if the reorder buffer entry writes to memory
                if (re.is_branch || re.is_jump) { re.branch_taken = b.branch_taken; re.actual_next_pc = b.branch_taken ? b.branch_target : b.fallthrough; } // set the branch taken flag and actual next program counter if the reorder buffer entry is a branch or jump
            }
        }

        for (auto& u : units) { // for each unit
            if (!b.has_exception) { u.capture((int)b.tag, b.value); } // capture the tag and value if the broadcast does not have an exception
        }
        lsq->capture(static_cast<int>(b.tag), b.value); // capture the tag and value
    } // end for each broadcast
} // end broadcastOnCDB

void Processor::stageFetch() {
    if (halted || exception || has_fetch_latch || flushed_this_cycle) { return; }
    if (pc < 0 || pc >= static_cast<int>(inst_memory.size())) { return; } // return if the program counter is less than 0 or greater than the size of the instruction memory

    Instruction inst = inst_memory[pc]; // get the instruction from the instruction memory by the program counter
    int predicted_next = pc + 1; // set the predicted next program counter to the program counter plus 1    
    if (isConditionalBranch(inst.op)) { // if the instruction is a conditional branch   
        predicted_next = bp.predict(pc, inst.imm, inst.op); // predict the next program counter if the instruction is a conditional branch
    } else if (inst.op == OpCode::J) { // if the instruction is a jump  
        predicted_next = pc + inst.imm; // set the predicted next program counter to the program counter plus the immediate
    }

    fetch_inst = inst; // set the fetch instruction to the instruction
    fetch_predicted_next_pc = predicted_next; // set the fetch predicted next program counter to the predicted next program counter
    has_fetch_latch = true; // set the fetch latch to true
    pc = predicted_next; // set the program counter to the predicted next program counter
} // end stageFetch

void Processor::stageDecode() {
    if (!has_fetch_latch || halted || exception) { return; } // return if the processor does not have a fetch latch, is halted, or has an exception
    if (rob_count >= static_cast<int>(ROB.size())) { return; } // return if the reorder buffer count is greater than the size of the reorder buffer

    Instruction inst = fetch_inst; // get the fetch instruction
    int unit_idx = getUnitIndex(inst.op); // get the unit index by the operation
    bool uses_lsq = (inst.op == OpCode::LW || inst.op == OpCode::SW); // set the uses load store queue flag to true if the instruction is a load or store   
    bool needs_rs = (unit_idx != -1) || uses_lsq; // set the needs reservation station flag to true if the unit index is not -1 or the instruction uses the load store queue

    if (needs_rs) { // if the instruction needs a reservation station
        if (uses_lsq) {
            if (!lsq->hasFreeEntry()) { return; } // return if the load store queue does not have a free entry
        } else {
            if (!units[unit_idx].hasFreeRSEntry()) { return; } // return if the unit does not have a free reservation station entry
        }
    }

    int rob_index = rob_tail; // set the reorder buffer index to the reorder buffer tail
    ROBEntry re;
    re.valid = true; // set the valid flag to true
    re.ready = false; // set the ready flag to false
    re.tag = next_tag++; // set the tag to the next tag
    re.seq = next_seq++; // set the sequence number to the next sequence number
    re.inst = inst; // set the instruction to the fetch instruction
    re.predicted_next_pc = fetch_predicted_next_pc; // set the predicted next program counter to the fetch predicted next program counter
    re.actual_next_pc = inst.pc + 1; // set the actual next program counter to the program counter plus 1
    re.is_branch = isConditionalBranch(inst.op); // set the is branch flag to true if the instruction is a conditional branch
    re.is_jump = (inst.op == OpCode::J); // set the is jump flag to true if the instruction is a jump
    re.writes_mem = (inst.op == OpCode::SW); // set the writes memory flag to true if the instruction is a store
    re.writes_reg = writesToRegister(inst.op) && inst.dest != 0; // set the writes register flag to true if the instruction writes to a register and the destination is not 0
    re.dest = inst.dest; // set the destination to the destination

    if (inst.op == OpCode::J) { // if the instruction is a jump
        re.ready = true;
        re.branch_taken = true; // set the branch taken flag to true
        re.actual_next_pc = inst.pc + inst.imm; // set the actual next program counter to the program counter plus the immediate
    }

    ROB[rob_index] = re; // set the reorder buffer entry to the reorder buffer entry
    tag_to_rob_index[re.tag] = rob_index; // set the tag to the reorder buffer index
    rob_tail = (rob_tail + 1) % static_cast<int>(ROB.size()); // set the reorder buffer tail to the reorder buffer tail plus 1 modulo the size of the reorder buffer
    rob_count++; // increment the reorder buffer count

    if (needs_rs) { // if the instruction needs a reservation station
        RSEntry rs;
        rs.busy = true; // set the busy flag to true
        rs.issued = false; // set the issued flag to false
        rs.op = inst.op; // set the operation to the operation
        rs.imm = inst.imm; // set the immediate to the immediate
        rs.pc = inst.pc; // set the program counter to the program counter
        rs.rob_tag = re.tag; // set the reorder buffer tag to the reorder buffer tag
        rs.seq = re.seq; // set the sequence number to the sequence number

        if (inst.op == OpCode::LW) { // if the instruction is a load
            bindSource(inst.src1, rs.src1_ready, rs.src1_val, rs.src1_tag);
            rs.src2_ready = true; // set the source 2 ready flag to true
            rs.src2_val = 0; // set the source 2 value to 0
        } else if (inst.op == OpCode::SW) { // if the instruction is a store    
            bindSource(inst.src1, rs.src1_ready, rs.src1_val, rs.src1_tag);
            bindSource(inst.src2, rs.src2_ready, rs.src2_val, rs.src2_tag); // bind the source 2 to the reservation station
        } else if (isUnaryImmediate(inst.op)) { // if the instruction is a unary immediate
            bindSource(inst.src1, rs.src1_ready, rs.src1_val, rs.src1_tag); // bind the source 1 to the reservation station
            rs.src2_ready = true; // set the source 2 ready flag to true
            rs.src2_val = 0; // set the source 2 value to 0 
        } else {
            bindSource(inst.src1, rs.src1_ready, rs.src1_val, rs.src1_tag); // bind the source 1 to the reservation station
            bindSource(inst.src2, rs.src2_ready, rs.src2_val, rs.src2_tag); // bind the source 2 to the reservation station
        }

        if (uses_lsq) { // if the instruction uses the load store queue
            lsq->allocateEntry(rs); // allocate the entry to the load store queue 
        } else {
            units[unit_idx].allocateRSEntry(rs); // allocate the reservation station entry to the unit
        }
    }

    if (writesToRegister(inst.op) && inst.dest > 0 && inst.dest < (int)RAT.size()) {
        RAT[inst.dest] = re.tag; // set the tag to the register address table
    }

    has_fetch_latch = false; // set the fetch latch to false
}

void Processor::stageExecuteAndBroadcast() {
    if (halted || exception) { return; } // return if the processor is halted or has an exception   

    for (auto& u : units) { // for each unit
        // At start of cycle, unit picks oldest ready RS entry.
        issueOldestReadyToPipeline(u); // issue the oldest ready reservation station entry to the pipeline  

        std::vector<UnitPipelineEntry> next_pipe; // next pipeline  
        for (auto pe : u.pipeline) { // for each pipeline entry
            pe.cycles_left--; // decrement the cycles left
            if (pe.cycles_left <= 0) { // if the cycle is finished
                if (pe.rs_index >= 0 && pe.rs_index < static_cast<int>(u.rs.size()) && u.rs[pe.rs_index].busy) { // if the reservation station entry is busy
                    UnitResult r = computeUnitResult(u.name, u.rs[pe.rs_index]); // compute the unit result
                    r.tag = u.rs[pe.rs_index].rob_tag; // set the tag to the reservation station entry tag
                    u.finished_results.push_back(r); // add the finished result to the finished results
                    u.has_result = true; // set the has result flag to true
                    if (r.has_exception) { u.has_exception = true; } // set the has exception flag to true
                    u.rs[pe.rs_index] = RSEntry{}; // clear the reservation station entry
                }
            } else { next_pipe.push_back(pe); } // add to next pipeline if not finished
        }
        u.pipeline.swap(next_pipe); // swap the pipeline with the next pipeline
    }

    executeLSQCycle();
    broadcastOnCDB();
}

void Processor::stageCommit() {
    if (halted || exception || rob_count == 0) { return; } // return if the processor is halted, has an exception, or the reorder buffer count is 0 

    ROBEntry& head = ROB[rob_head]; // get the head of the reorder buffer
    if (!head.valid || !head.ready) { return; } // return if the head is not valid or not ready

    if (head.has_exception) { // if the head has an exception
        pc = head.inst.pc; // set the program counter to the program counter of the head
        exception = true; // set the exception to true
        flush(); // flush the processor
        halted = true; // set the halted to true
        return;
    }

    if (head.writes_mem) { // if the head writes to memory
        if (head.store_addr < 0 || head.store_addr >= static_cast<int>(Memory.size())) { // if the store address is less than 0 or greater than the size of the memory
            pc = head.inst.pc; // set the program counter to the program counter of the head
            exception = true; // set the exception to true
            flush(); // flush the processor
            halted = true; // set the halted to true
            return;
        }
        Memory[head.store_addr] = head.store_data; // set the memory at the store address to the store data
    }

    if (head.writes_reg && head.dest > 0 && head.dest < (int)ARF.size()) { // if the head writes to a register and the destination is not 0 
        ARF[head.dest] = head.value; // set the value to the register address table
        if (RAT[head.dest] == head.tag) { RAT[head.dest] = -1; } // set the tag to the register address table to -1 if the tag is the same as the head tag
    }

    bool do_flush = false;
    int flush_target_pc = 0;

    if (head.is_branch) {
        bool was_correct = (head.predicted_next_pc == head.actual_next_pc);
        bp.update(head.inst.pc, head.actual_next_pc, head.branch_taken, was_correct);
        if (!was_correct) { do_flush = true; flush_target_pc = head.actual_next_pc; }
    }

    tag_to_rob_index.erase(head.tag);
    ROB[rob_head] = ROBEntry{};
    rob_head = (rob_head + 1) % static_cast<int>(ROB.size());
    rob_count--;

    if (do_flush) {
        flush();
        pc = flush_target_pc;
        flushed_this_cycle = true;
    }
}

bool Processor::step() {
    if (halted) { return false; }

    clock_cycle++;
    flushed_this_cycle = false;
    stageCommit();
    stageExecuteAndBroadcast();
    stageDecode();
    stageFetch();

    bool has_unit_work = false; // set the has unit work flag to false  
    for (const auto& u : units) { // for each unit
        if (!u.pipeline.empty()) {
            has_unit_work = true; // set the has unit work flag to true
            break;
        }
        for (const auto& e : u.rs) { // for each reservation station entry
            if (e.busy) { // if the reservation station entry is busy
                has_unit_work = true; // set the has unit work flag to true     
                break; // break if the reservation station entry is busy    
            }
        }
        if (has_unit_work) break; // break if the has unit work flag is true    
    }

    bool has_lsq_work = !lsq->pipeline.empty(); // set the has load store queue work flag to true if the load store queue pipeline is not empty  
    if (!has_lsq_work) { // if the has load store queue work flag is false
        for (const auto& e : lsq->entries) { // for each load store queue entry
            if (e.busy) { // if the load store queue entry is busy
                has_lsq_work = true; // set the has load store queue work flag to true
                break; // break if the load store queue entry is busy    
            }
        }
    } // end if the has load store queue work flag is false

    bool done = (!exception && !has_fetch_latch && pc >= static_cast<int>(inst_memory.size()) && rob_count == 0 && !has_unit_work && !has_lsq_work); // set the done flag to true if the exception flag is false, the fetch latch flag is false, the program counter is greater than or equal to the size of the instruction memory, the reorder buffer count is 0, the has unit work flag is false, and the has load store queue work flag is false    
    if (done) { // if the done flag is true 
        halted = true; // set the halted to true
        return false; // return false
    }

    return !halted; // return true if the processor is not halted    
} // end step

void Processor::dumpArchitecturalState() { // dump the architectural state
    std::cout << "\n=== ARCHITECTURAL STATE (CYCLE " << clock_cycle << ") ===\n";
    for (int i = 0; i < static_cast<int>(ARF.size()); i++) {
        std::cout << "x" << i << ": " << std::setw(4) << ARF[i] << " | "; // print the register file
        if ((i + 1) % 8 == 0) std::cout << std::endl; // print a new line if the register index is a multiple of 8
    }
    if (exception) { std::cout << "EXCEPTION raised by instruction " << pc + 1 << std::endl; } // print the exception if the exception flag is true
    std::cout << "Branch Predictor Stats: " << bp.correct_predictions << "/" << bp.total_branches << " correct.\n"; // print the branch predictor stats
} // end dumpArchitecturalState

std::string Processor::trim(const std::string& s) { // trim the string
    int i = 0; // set the index to 0
    int j = static_cast<int>(s.size()) - 1; // set the index to the size of the string minus 1
    while (i <= j && std::isspace(static_cast<unsigned char>(s[i]))) i++; // increment the index if the character is a space
    while (j >= i && std::isspace(static_cast<unsigned char>(s[j]))) j--; // decrement the index if the character is a space
    if (i > j) return ""; // return an empty string if the index is greater than the index
    return s.substr(i, j - i + 1); // return the substring from the index to the index plus 1
} // end trim

std::string Processor::stripComments(const std::string& s) { // strip the comments from the string
    std::size_t p = s.find('#'); // find the comment in the string          
    if (p == std::string::npos) return s; // return the string if the comment is not found
    return s.substr(0, p); // return the substring from the start of the string to the comment
} // end stripComments

std::vector<std::string> Processor::splitComma(const std::string& s) { // split the string by the comma
    std::vector<std::string> out; // output vector
    std::string cur; // current string
    for (char c : s) { // for each character in the string
        if (c == ',') { out.push_back(trim(cur)); cur.clear(); } // add the current string to the output vector and clear the current string if the character is a comma
        else { cur.push_back(c); } // add the character to the current string
    }
    if (!cur.empty()) out.push_back(trim(cur)); // add the current string to the output vector if the current string is not empty
    return out; // return the output vector
} // end splitComma

int Processor::parseReg(const std::string& token) { // parse the register
    std::string t = trim(token); // trim the token
    if (t.size() < 2 || (t[0] != 'x' && t[0] != 'X')) { throw std::runtime_error("Bad register token"); } // throw an error if the token is not a register
    return std::stoi(t.substr(1)); // return the register number
} // end parseReg

bool Processor::isIntegerToken(const std::string& t) { // check if the token is an integer      
    if (t.empty()) return false; // return false if the token is empty
    int i = 0; // set the index to 0
    if (t[0] == '-' || t[0] == '+') i = 1; // set the index to 1 if the first character is a minus or plus
    if (i >= static_cast<int>(t.size())) return false; // return false if the index is greater than or equal to the size of the token
    for (; i < static_cast<int>(t.size()); i++) { // for each character in the token
        if (!std::isdigit(static_cast<unsigned char>(t[i]))) return false; // return false if the character is not a digit
    }
    return true; // return true
} // end isIntegerToken

int Processor::parseImmOrLabel(const std::string& t,
                               const std::unordered_map<std::string, int>& code_labels,
                               const std::unordered_map<std::string, int>& mem_labels,
                               int current_pc,
                               bool relative_for_code_labels) {
    std::string tok = trim(t);
    if (isIntegerToken(tok)) { return std::stoi(tok); }

    auto cit = code_labels.find(tok);
    if (cit != code_labels.end()) {
        return relative_for_code_labels ? (cit->second - current_pc) : cit->second;
    }
    auto mit = mem_labels.find(tok);
    if (mit != mem_labels.end()) {
        return mit->second;
    }
    throw std::runtime_error("Unknown label: " + tok);
}


Instruction Processor::parseInstruction(const std::string& line, // parse the instruction    
                                        int current_pc,
                                        const std::unordered_map<std::string, int>& code_labels,
                                        const std::unordered_map<std::string, int>& mem_labels) {
    Instruction inst{}; // create a new instruction
    inst.dest = -1; // set the destination to -1
    inst.src1 = -1; // set the source 1 to -1
    inst.src2 = -1; // set the source 2 to -1
    inst.imm = 0; // set the immediate to 0
    inst.pc = current_pc; // set the program counter to the current program counter

    std::string cleaned = trim(line); // trim the line
    std::istringstream op_stream(cleaned); // set the operation stream
    std::string op; // set the operation
    op_stream >> op; // set the operation
    std::string args = trim(cleaned.substr(op.size())); // trim the arguments

    auto split_args = [&](const std::string& raw_args) { // split the arguments
        std::string normalized = raw_args; // set the normalized arguments
        for (char& c : normalized) { if (c == ',') { c = ' '; } } // set the character to a space if the character is a comma
        std::istringstream iss(normalized); // set the instruction stream
        std::vector<std::string> toks; // set the tokens
        std::string tok; // set the token   
        while (iss >> tok) { toks.push_back(tok); } // add the token to the tokens
        return toks; // return the tokens
    }; // end split_args

    auto parse_mem_operand = [&](const std::string& operand, int& base_reg, int& offset) { // parse the memory operand  
        std::string o = trim(operand); // trim the operand  
        std::size_t l = o.find('('); // find the left parenthesis in the operand
        std::size_t r = o.find(')'); // find the right parenthesis in the operand
        if (l == std::string::npos || r == std::string::npos || r <= l) { throw std::runtime_error("Bad memory operand"); } // throw an error if the left parenthesis is not found or the right parenthesis is not found or the right parenthesis is less than or equal to the left parenthesis
        std::string off = trim(o.substr(0, l)); // trim the offset
        std::string base = trim(o.substr(l + 1, r - l - 1)); // trim the base
        base_reg = parseReg(base); // parse the base register
        offset = parseImmOrLabel(off, code_labels, mem_labels, current_pc, false); // parse the offset
    }; // end parse_mem_operand

    std::vector<std::string> a = split_args(args); // split the arguments

    auto require_args = [&](int needed) { // require the arguments  
        if (static_cast<int>(a.size()) < needed) { throw std::runtime_error("Malformed instruction: " + line); } // throw an error if the size of the arguments is less than the needed arguments
    }; // end require_args

    if (op == "add") { // if the operation is add
        require_args(3); // require the arguments
        inst.op = OpCode::ADD; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.src2 = parseReg(a[2]);
    } else if (op == "sub") {
        require_args(3);
        inst.op = OpCode::SUB; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.src2 = parseReg(a[2]);
    } else if (op == "addi") {
        require_args(3);
        inst.op = OpCode::ADDI; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.imm = parseImmOrLabel(a[2], code_labels, mem_labels, current_pc, false);
    } else if (op == "mul") {
        require_args(3);
        inst.op = OpCode::MUL; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.src2 = parseReg(a[2]);
    } else if (op == "div") {
        require_args(3);
        inst.op = OpCode::DIV; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.src2 = parseReg(a[2]);
    } else if (op == "rem") {
        require_args(3);
        inst.op = OpCode::REM; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.src2 = parseReg(a[2]);
    } else if (op == "lw") {
        require_args(2);
        inst.op = OpCode::LW; inst.dest = parseReg(a[0]); parse_mem_operand(a[1], inst.src1, inst.imm);
    } else if (op == "sw") {
        require_args(2);
        inst.op = OpCode::SW; inst.src2 = parseReg(a[0]); parse_mem_operand(a[1], inst.src1, inst.imm);
    } else if (op == "beq") {
        require_args(3);
        inst.op = OpCode::BEQ; inst.src1 = parseReg(a[0]); inst.src2 = parseReg(a[1]); inst.imm = parseImmOrLabel(a[2], code_labels, mem_labels, current_pc, true);
    } else if (op == "bne") {
        require_args(3);
        inst.op = OpCode::BNE; inst.src1 = parseReg(a[0]); inst.src2 = parseReg(a[1]); inst.imm = parseImmOrLabel(a[2], code_labels, mem_labels, current_pc, true);
    } else if (op == "blt") {
        require_args(3);
        inst.op = OpCode::BLT; inst.src1 = parseReg(a[0]); inst.src2 = parseReg(a[1]); inst.imm = parseImmOrLabel(a[2], code_labels, mem_labels, current_pc, true);
    } else if (op == "ble") {
        require_args(3);
        inst.op = OpCode::BLE; inst.src1 = parseReg(a[0]); inst.src2 = parseReg(a[1]); inst.imm = parseImmOrLabel(a[2], code_labels, mem_labels, current_pc, true);
    } else if (op == "j") {
        require_args(1);
        inst.op = OpCode::J; inst.imm = parseImmOrLabel(a[0], code_labels, mem_labels, current_pc, true);
    } else if (op == "slt") {
        require_args(3);
        inst.op = OpCode::SLT; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.src2 = parseReg(a[2]);
    } else if (op == "slti") {
        require_args(3);
        inst.op = OpCode::SLTI; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.imm = parseImmOrLabel(a[2], code_labels, mem_labels, current_pc, false);
    } else if (op == "and") {
        require_args(3);
        inst.op = OpCode::AND; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.src2 = parseReg(a[2]);
    } else if (op == "or") {
        require_args(3);
        inst.op = OpCode::OR; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.src2 = parseReg(a[2]);
    } else if (op == "xor") {
        require_args(3);
        inst.op = OpCode::XOR; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.src2 = parseReg(a[2]);
    } else if (op == "andi") {
        require_args(3);
        inst.op = OpCode::ANDI; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.imm = parseImmOrLabel(a[2], code_labels, mem_labels, current_pc, false);
    } else if (op == "ori") {
        require_args(3);
        inst.op = OpCode::ORI; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.imm = parseImmOrLabel(a[2], code_labels, mem_labels, current_pc, false);
    } else if (op == "xori") {
        require_args(3);
        inst.op = OpCode::XORI; inst.dest = parseReg(a[0]); inst.src1 = parseReg(a[1]); inst.imm = parseImmOrLabel(a[2], code_labels, mem_labels, current_pc, false);
    } else {
        throw std::runtime_error("Unknown opcode: " + op);
    }

    return inst;
}

bool Processor::isConditionalBranch(OpCode op) { // check if the operation is a conditional branch
    return op == OpCode::BEQ || op == OpCode::BNE || op == OpCode::BLT || op == OpCode::BLE;
} // end isConditionalBranch

bool Processor::writesToRegister(OpCode op) { // check if the operation writes to a register
    return op == OpCode::ADD || op == OpCode::SUB || op == OpCode::ADDI ||
           op == OpCode::MUL || op == OpCode::DIV || op == OpCode::REM ||
           op == OpCode::LW || op == OpCode::SLT || op == OpCode::SLTI ||
           op == OpCode::AND || op == OpCode::OR || op == OpCode::XOR ||
           op == OpCode::ANDI || op == OpCode::ORI || op == OpCode::XORI;
}

bool Processor::isUnaryImmediate(OpCode op) { // check if the operation is a unary immediate
    return op == OpCode::ADDI || op == OpCode::SLTI || op == OpCode::ANDI || op == OpCode::ORI || op == OpCode::XORI;
} // end isUnaryImmediate

int Processor::getUnitIndex(OpCode op) const { // get the unit index    
    if (op == OpCode::ADD || op == OpCode::SUB || op == OpCode::ADDI || op == OpCode::SLT || op == OpCode::SLTI) return adder_index;
    if (op == OpCode::MUL) return mult_index; // return the multiplier index
    if (op == OpCode::DIV || op == OpCode::REM) return div_index; // return the divider index
    if (op == OpCode::BEQ || op == OpCode::BNE || op == OpCode::BLT || op == OpCode::BLE) return branch_index; // return the branch index
    if (op == OpCode::AND || op == OpCode::OR || op == OpCode::XOR || op == OpCode::ANDI || op == OpCode::ORI || op == OpCode::XORI) return logic_index; // return the logic index
    return -1; // return -1
} // end getUnitIndex

void Processor::bindSource(int reg, bool& ready, int& value, long long& tag) { // bind the source
    if (reg < 0 || reg >= static_cast<int>(ARF.size())) { // if the register is less than 0 or greater than or equal to the size of the ARF
        ready = true;
        value = 0; // set the value to 0
        tag = -1; // set the tag to -1
        return; // return
    }

    long long t = RAT[reg]; // set the tag to the register tag
    if (t == -1) { // if the tag is -1
        ready = true; // set the ready to true
        value = ARF[reg]; // set the value to the register value
        tag = -1; // set the tag to -1
        return; // return
    }

    auto it = tag_to_rob_index.find(t); // find the tag in the tag to ROB index
    if (it != tag_to_rob_index.end() && ROB[it->second].valid && ROB[it->second].ready) { // if the tag is in the tag to ROB index and the ROB is valid and ready
        ready = true; // set the ready to true
        value = ROB[it->second].value; // set the value to the ROB value
        tag = -1; // set the tag to -1
        return; // return
    } else {
        ready = false; // set the ready to false
        value = 0; // set the value to 0
        tag = t; // set the tag to the tag
        return; // return
    }
} // end bindSource

bool Processor::isOverflow32(long long x) { // check if the value is an overflow
    return x < static_cast<long long>(std::numeric_limits<int>::min()) ||
           x > static_cast<long long>(std::numeric_limits<int>::max());
} // end isOverflow32

long long Processor::evalSeq(const RSEntry& a, const RSEntry& b) { // evaluate the sequence 
    if (a.seq < b.seq) return -1; // return -1 if the sequence of a is less than the sequence of b
    if (a.seq > b.seq) return 1; // return 1 if the sequence of a is greater than the sequence of b 
    return 0; // return 0 if the sequence of a is equal to the sequence of b
} // end evalSeq

void Processor::issueOldestReadyToPipeline(ExecutionUnit& u) { // issue the oldest ready reservation station entry to the pipeline
    int pick = -1; // set the pick to -1    
    for (int i = 0; i < static_cast<int>(u.rs.size()); i++) { // for each reservation station entry in the pipeline
        const RSEntry& e = u.rs[i];
        if (!e.busy || e.issued || !e.src1_ready || !e.src2_ready) continue; // continue if the entry is not busy, issued, source 1 is not ready, or source 2 is not ready
        if (pick == -1 || e.seq < u.rs[pick].seq) pick = i; // set the pick to the index if the pick is -1 or the sequence of the entry is less than the sequence of the pick
    }

    if (pick != -1) { // if the pick is not -1  
        u.rs[pick].issued = true; // set the issued flag to true
        UnitPipelineEntry pe; // create a new unit pipeline entry
        pe.busy = true; // set the busy flag to true
        pe.cycles_left = std::max(1, u.latency); // set the cycles left to the maximum of 1 and the latency
        pe.rs_index = pick; // set the RS index to the pick
        u.pipeline.push_back(pe); // add the unit pipeline entry to the pipeline
    }
} // end issueOldestReadyToPipeline 

UnitResult Processor::computeUnitResult(UnitType unit_name, const RSEntry& e) { // compute the unit result 
    UnitResult r; // create a new unit result   
    r.valid = true; // set the valid flag to true   
    r.tag = e.rob_tag; // set the tag to the ROB tag

    long long v1 = e.src1_val; // set the source 1 value to the value of the source 1   
    long long v2 = e.src2_val; // set the source 2 value to the value of the source 2   
    long long ans = 0; // set the answer to 0

    if (unit_name == UnitType::ADDER) { // if the unit name is ADDER
        if (e.op == OpCode::ADD) { // if the operation is ADD   
            ans = v1 + v2; // set the answer to the source 1 value plus the source 2 value
            if (isOverflow32(ans)) r.has_exception = true; // set the has exception flag to true if the answer is an overflow 
            r.value = static_cast<int>(ans); // set the value to the answer 
        } else if (e.op == OpCode::SUB) { // if the operation is SUB    
            ans = v1 - v2; // set the answer to the source 1 value minus the source 2 value
            if (isOverflow32(ans)) r.has_exception = true; // set the has exception flag to true if the answer is an overflow 
            r.value = static_cast<int>(ans); // set the value to the answer 
        } else if (e.op == OpCode::ADDI) { // if the operation is ADDI   
            ans = v1 + static_cast<long long>(e.imm); // set the answer to the source 1 value plus the immediate value
            if (isOverflow32(ans)) r.has_exception = true; // set the has exception flag to true if the answer is an overflow 
            r.value = static_cast<int>(ans); // set the value to the answer 
        } else if (e.op == OpCode::SLT) {
            r.value = (e.src1_val < e.src2_val) ? 1 : 0;
        } else if (e.op == OpCode::SLTI) { // if the operation is SLTI   
            r.value = (e.src1_val < e.imm) ? 1 : 0; // set the value to 1 if the source 1 value is less than the immediate value, otherwise set the value to 0
        }
    } else if (unit_name == UnitType::MULTIPLIER) { // if the unit name is MULTIPLIER   
        ans = v1 * v2; // set the answer to the source 1 value times the source 2 value
        if (isOverflow32(ans)) r.has_exception = true; // set the has exception flag to true if the answer is an overflow 
        r.value = static_cast<int>(ans); // set the value to the answer 
    } else if (unit_name == UnitType::DIVIDER) { // if the unit name is DIVIDER   
        if (e.src2_val == 0) { // if the source 2 value is 0   
            r.has_exception = true; // set the has exception flag to true
            r.value = 0; // set the value to 0
        } else if (e.op == OpCode::DIV) { // if the operation is DIV   
            ans = static_cast<long long>(e.src1_val) / static_cast<long long>(e.src2_val); 
            if (isOverflow32(ans)) r.has_exception = true; // set the has exception flag to true if the answer is an overflow 
            r.value = static_cast<int>(ans); // set the value to the answer 
        } else if (e.op == OpCode::REM) { // if the operation is REM   
            ans = static_cast<long long>(e.src1_val) % static_cast<long long>(e.src2_val);
            if (isOverflow32(ans)) r.has_exception = true; // set the has exception flag to true if the answer is an overflow 
            r.value = static_cast<int>(ans); // set the value to the answer 
        }
    } else if (unit_name == UnitType::LOGIC) {
        if (e.op == OpCode::AND) r.value = e.src1_val & e.src2_val;
        else if (e.op == OpCode::OR) r.value = e.src1_val | e.src2_val;
        else if (e.op == OpCode::XOR) r.value = e.src1_val ^ e.src2_val;
        else if (e.op == OpCode::ANDI) r.value = e.src1_val & e.imm;
        else if (e.op == OpCode::ORI) r.value = e.src1_val | e.imm;
        else if (e.op == OpCode::XORI) r.value = e.src1_val ^ e.imm;
    } else if (unit_name == UnitType::BRANCH) {
        bool taken = false; // set the taken to false
        if (e.op == OpCode::BEQ) taken = (e.src1_val == e.src2_val); // set the taken to true if the source 1 value is equal to the source 2 value
        else if (e.op == OpCode::BNE) taken = (e.src1_val != e.src2_val); // set the taken to true if the source 1 value is not equal to the source 2 value
        else if (e.op == OpCode::BLT) taken = (e.src1_val < e.src2_val); // set the taken to true if the source 1 value is less than the source 2 value
        else if (e.op == OpCode::BLE) taken = (e.src1_val <= e.src2_val); // set the taken to true if the source 1 value is less than or equal to the source 2 value
        r.has_branch_data = true; // set the has branch data flag to true
        r.branch_taken = taken; // set the branch taken to the taken
        r.branch_target = e.pc + e.imm; // set the branch target to the program counter plus the immediate value
        r.fallthrough = e.pc + 1; // set the fallthrough to the program counter plus 1
    }
    return r; // return the unit result
}

void Processor::executeLSQCycle() { // execute the load store queue cycle
    int oldest = -1; // set the oldest to -1
    for (int i = 0; i < static_cast<int>(lsq->entries.size()); i++) { // for each entry in the load store queue
        const RSEntry& e = lsq->entries[i]; // set the entry to the entry in the load store queue
        if (!e.busy || e.issued) continue; // continue if the entry is not busy or issued
        if (oldest == -1 || e.seq < lsq->entries[oldest].seq) { // set the oldest to the index if the oldest is -1 or the sequence of the entry is less than the sequence of the oldest
            oldest = i; // set the oldest to the index
        }
    }
    if (oldest != -1) { // if the oldest is not -1
        RSEntry& e = lsq->entries[oldest]; // set the entry to the entry in the load store queue
        if (!e.issued && e.src1_ready && e.src2_ready) { // if the entry is not issued and source 1 is ready and source 2 is ready  
            bool has_store_inflight = false; // set the has store inflight to false
            bool has_any_inflight = false; // set the has any inflight to false
            for (const auto& pe : lsq->pipeline) { // for each pipeline entry in the load store queue
                if (!pe.busy) continue; // continue if the pipeline entry is not busy
                has_any_inflight = true; // set the has any inflight to true
                int idx = pe.rs_index; // set the index to the index of the pipeline entry
                if (idx >= 0 && idx < static_cast<int>(lsq->entries.size()) && lsq->entries[idx].busy && lsq->entries[idx].op == OpCode::SW) { // if the index is greater than or equal to 0 and less than the size of the load store queue entries and the entry is busy and the operation is SW
                    has_store_inflight = true; // set the has store inflight to true
                    break; // break the loop
                }
            }

            // Keep stores strictly serialized in LSQ while still allowing
            // in-order pipelining for other memory operations.
            bool allow_issue = false; // set the allow issue to false   
            if (e.op == OpCode::SW) { // if the operation is SW
                allow_issue = !has_any_inflight; // set the allow issue to true if there is no any inflight
            } else { // if the operation is not SW
                allow_issue = !(e.op == OpCode::SW && has_store_inflight); // set the allow issue to true if there is no store inflight
            }

            if (e.src1_ready && e.src2_ready && allow_issue) { // if the source 1 is ready and source 2 is ready and the allow issue is true
                e.issued = true; // set the issued flag to true
                UnitPipelineEntry pe; // create a new unit pipeline entry
                pe.busy = true; // set the busy flag to true
                pe.cycles_left = std::max(1, lsq->latency); // set the cycles left to the maximum of 1 and the latency
                pe.rs_index = oldest; // set the RS index to the oldest
                lsq->pipeline.push_back(pe); // add the unit pipeline entry to the pipeline
            }
        }
    }

    std::vector<UnitPipelineEntry> next_pipe; // set the next pipeline to the next pipeline 
    for (auto pe : lsq->pipeline) { // for each pipeline entry in the load store queue
        pe.cycles_left--; // decrement the cycles left
        if (pe.cycles_left <= 0) { // if the cycles left is less than or equal to 0
            int idx = pe.rs_index; // set the index to the index of the pipeline entry
            if (idx >= 0 && idx < static_cast<int>(lsq->entries.size()) && lsq->entries[idx].busy) { // if the index is greater than or equal to 0 and less than the size of the load store queue entries and the entry is busy
                const RSEntry e = lsq->entries[idx]; // set the entry to the entry in the load store queue
                UnitResult r; // create a new unit result
                r.valid = true; // set the valid flag to true
                r.tag = e.rob_tag; // set the tag to the ROB tag

                long long addr64 = static_cast<long long>(e.src1_val) + static_cast<long long>(e.imm); // set the address to the source 1 value plus the immediate value
                bool addr_bad = isOverflow32(addr64) || addr64 < 0 || addr64 >= static_cast<long long>(Memory.size()); // set the address bad to true if the address is an overflow, less than 0, or greater than or equal to the size of the memory    

                if (e.op == OpCode::LW) {
                    if (addr_bad) { // if the address is bad
                        r.has_exception = true; // set the has exception flag to true
                        r.value = 0; // set the value to 0
                    } else { // if the address is not bad
                        r.value = Memory[static_cast<int>(addr64)]; // set the value to the memory at the address
                    }
                } else {
                    if (addr_bad) { // if the address is bad    
                        r.has_exception = true; // set the has exception flag to true
                        r.value = 0; // set the value to 0
                    } else { // if the address is not bad
                        r.value = Memory[static_cast<int>(addr64)]; // set the value to the memory at the address
                    }
                    r.has_memory_data = true; // set the has memory data flag to true
                    r.memory_addr = static_cast<int>(addr64); // set the memory address to the address
                    r.store_data = e.src2_val; // set the store data to the source 2 value
                }

                lsq->finished_results.push_back(r); // add the unit result to the finished results  
                lsq->has_result = true; // set the has result flag to true
                if (r.has_exception) { // if the has exception flag is true
                    lsq->has_exception = true; // set the has exception flag to true
                }

                lsq->entries[idx] = RSEntry{}; // clear the entry in the load store queue
            }
        } else {
            next_pipe.push_back(pe); // add the pipeline entry to the next pipeline
        }
    }
    lsq->pipeline.swap(next_pipe); // swap the pipeline with the next pipeline  
}
