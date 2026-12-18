# PC test harness. Run `make` inside tools/pctest (paths are relative, no machine-specific folders).
SRC=../../app/src/main/cpp
CXXFLAGS=-std=c++17 -O2 -Wall -Wextra $(EXTRA)
OBJS=$(patsubst $(SRC)/%.cpp,o/%.o,$(filter-out $(SRC)/pipeline.cpp $(SRC)/jni_bridge.cpp,$(wildcard $(SRC)/*.cpp)))
all: realtest
o/%.o: $(SRC)/%.cpp $(wildcard $(SRC)/*.h)
	@mkdir -p o; g++ $(CXXFLAGS) -c $< -o $@
realtest: $(OBJS) realtest.cpp
	g++ $(CXXFLAGS) -I$(SRC) realtest.cpp $(OBJS) -lpthread -o $@
solvertest: $(OBJS) solvertest.cpp
	g++ $(CXXFLAGS) -I$(SRC) solvertest.cpp $(OBJS) -lpthread -o $@
normtest: $(OBJS) normtest.cpp
	g++ $(CXXFLAGS) -I$(SRC) normtest.cpp $(OBJS) -lpthread -o $@
ottest: $(OBJS) ottest.cpp
	g++ $(CXXFLAGS) -I$(SRC) ottest.cpp $(OBJS) -lpthread -o $@
advaudio_test: $(OBJS) advaudio_test.cpp
	g++ $(CXXFLAGS) -I$(SRC) advaudio_test.cpp $(OBJS) -lpthread -o $@
# the checks that need no video: known-answer solver tests, HDR / VFR normalisation, colour transport, advanced audio (needs speech.f32, optional)
check: solvertest normtest ottest
	./solvertest && ./normtest && ./ottest
clean:
	rm -rf o realtest solvertest normtest ottest advaudio_test
