run: compilerservice.cpp $(wildcard *.hpp ../comm/*.hpp) ../comm/httplib.h
	g++ -o $@ $< -std=c++11 -ljsoncpp -lpthread
.PHONY:clean
clean:
	rm -rf run;