CXX := g++
CXXFLAGS := -std=c++17 -O3 -Wall -Wextra -Iinclude

HEADERS := $(wildcard include/*.hpp)
LIB_SRCS := src/material_patterns.cpp src/eas_analyzer.cpp src/eas_report.cpp
LIB_OBJS := $(LIB_SRCS:.cpp=.o)

TARGET := eas_tool
TEST_TARGET := test_eas

.PHONY: all test clean

all: $(TARGET)

$(TARGET): src/main.o $(LIB_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(TEST_TARGET): tests/test_eas.o $(LIB_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

src/%.o: src/%.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

tests/%.o: tests/%.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

test: $(TEST_TARGET)
	./$(TEST_TARGET)

clean:
	rm -f $(TARGET) $(TEST_TARGET) src/*.o tests/*.o
