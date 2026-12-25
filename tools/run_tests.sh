#!/bin/sh
# Host-side tests (no hardware needed): engine + sampler, network-side code (MP3/JSON), UI logic against stubs.
cd "$(dirname "$0")" || exit 1
CXX="g++ -std=gnu++11 -Wall -Wextra -Wno-unused-parameter -Wno-unused-result"
status=0
run() { # name, then compile command; runs ./binary and requires "ALL PASSED"
	name=$1; shift
	if ! "$@"; then echo "$name: BUILD FAILED"; status=1; return; fi
	if ./$name | tee /tmp/gb_$name.log | grep -q "ALL PASSED"; then echo "$name: ALL PASSED"; else echo "$name: FAILED"; grep FAIL /tmp/gb_$name.log; status=1; fi
}
run host_test $CXX -O2 -I.. host_test.cpp ../src/Core/Engine.cpp -o host_test
run net_test  $CXX -O2 -I.. net_test.cpp ../src/Net/Mp3Decode.cpp -o net_test
run ui_sim    $CXX -O1 -Istubs -I.. -I../src ui_sim.cpp ../src/Ui/Ui.cpp ../src/Core/Engine.cpp ../src/Hal/Storage.cpp ../src/Hal/SampleStore.cpp stubs/FakeNet.cpp -o ui_sim
# ESP-only files: syntax/type check against API stubs (cannot be executed on a PC)
# (esp = modern core API, esp_old = core <= 1.0.4 without setInsecure/setFollowRedirects)
for api in esp esp_old; do
	for f in ../src/Net/Freesound.cpp ../src/Hal/SampleStore.cpp ../src/Hal/Storage.cpp; do
		if $CXX -DARDUINO=10805 -fsyntax-only -Istubs/$api -I.. -I../src $f; then echo "compile-check $(basename $f) [$api]: ok"; else echo "compile-check $f [$api]: FAILED"; status=1; fi
	done
done
exit $status
