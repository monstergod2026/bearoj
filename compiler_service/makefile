run: compiler_service.cpp $(wildcard *.h ../comm/*.h) ../comm/httplib.h
	g++ -o $@ $< -std=c++11 -ljsoncpp -lpthread
.PHONY:clean
clean:
	rm -rf run;