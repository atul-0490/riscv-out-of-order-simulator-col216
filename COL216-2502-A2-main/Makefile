# Compiler and flags
CXX = g++
CXXFLAGS = -std=c++17 -Wall
SIM_SRCS = Processor.cpp ExecutionUnit.cpp LoadStoreQueue.cpp BranchPredictor.cpp

# ==========================================
# make compile FILE=<filename.cpp>
# ==========================================
# This target should compile your files with the provided 
# main.cpp. The main.cpp will always #include "Processor.h" 
# and will have its own main() function.
compile:
	@echo "Compiling simulator:"
	$(CXX) $(CXXFLAGS) $(FILE) $(SIM_SRCS) -o main
	@echo "Build successful, 'main' created."

# ==========================================
# make run FILE=<filename.s>
# ==========================================
# Update this target to run whatever script or 
# program you wrote to preprocess the assembly labels. 
# Example below assumes a Python script named 'compiler.py'.
run:
	@echo "Preprocessing $(FILE)..."
	$(CXX) $(CXXFLAGS) compiler.cpp -o compiler
	./compiler $(FILE)
	@echo "Preprocessing complete."