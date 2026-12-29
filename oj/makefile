# 根据 oj_control.hpp 当前包含的 Model 决定是否链接 MySQL
ifneq ($(shell grep -E '^[[:space:]]*#[[:space:]]*include[[:space:]]*"oj_model_mysql.hpp"' oj_control.hpp),)
MYSQL_CFLAGS = $(shell mysql_config --cflags)
MYSQL_LIBS = $(shell mysql_config --libs)
endif

run: oj_run.cpp $(wildcard *.hpp ../comm/*.hpp) ../comm/httplib.h
	g++ -o $@ $< -std=c++11 $(MYSQL_CFLAGS) -lctemplate -lpthread -ljsoncpp $(MYSQL_LIBS)
.PHONY:clean
clean:
	rm -rf run;

.PHONY: test
test:
	@set -e; bin=$$(mktemp); trap 'rm -f "$$bin"' EXIT; \
	g++ -std=c++11 tests/judge_queue_test.cpp -ljsoncpp -pthread -o "$$bin"; \
	timeout 10s "$$bin"
