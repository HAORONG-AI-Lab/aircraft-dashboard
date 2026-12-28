.PHONY: all common app-manager cmd-runner log-collector drogon test clean

JOBS ?= 4

all: common app-manager cmd-runner log-collector drogon

common:
	cmake -S aircraft-common-cpp -B aircraft-common-cpp/build
	cmake --build aircraft-common-cpp/build -j$(JOBS)

app-manager:
	cmake -S app-manager-cpp -B app-manager-cpp/build
	cmake --build app-manager-cpp/build -j$(JOBS)

cmd-runner:
	cmake -S cmd-runner-cpp -B cmd-runner-cpp/build
	cmake --build cmd-runner-cpp/build -j$(JOBS)

log-collector:
	cmake -S log-collector-cpp -B log-collector-cpp/build
	cmake --build log-collector-cpp/build -j$(JOBS)

drogon:
	cmake -S drogon-server -B drogon-server/build
	cmake --build drogon-server/build -j$(JOBS)

test: all
	ctest --test-dir aircraft-common-cpp/build --output-on-failure
	ctest --test-dir app-manager-cpp/build --output-on-failure
	ctest --test-dir cmd-runner-cpp/build --output-on-failure
	ctest --test-dir log-collector-cpp/build --output-on-failure
	ctest --test-dir drogon-server/build --output-on-failure

clean:
	rm -rf aircraft-common-cpp/build app-manager-cpp/build cmd-runner-cpp/build log-collector-cpp/build drogon-server/build
