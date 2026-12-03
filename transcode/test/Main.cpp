#include <cppunit/TestListener.h>
#include <cppunit/TestResult.h>
#include <cppunit/extensions/TestFactoryRegistry.h>
#include <cppunit/ui/text/TestRunner.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace {

// Opt-in (TRANSCODE_TEST_TIMING=1): prints the wall time of every test case, to keep the suite's runtime in check.
class TimingListener: public CppUnit::TestListener {
public:
  void startTest(CppUnit::Test*) override {
    m_start = std::chrono::steady_clock::now();
  }

  void endTest(CppUnit::Test* test) override {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - m_start);
    std::fprintf(stderr, "[timing] %6lld ms  %s\n", static_cast<long long>(ms.count()), test->getName().c_str());
  }

private:
  std::chrono::steady_clock::time_point m_start;
};

} // namespace

int main() {
  CppUnit::TextUi::TestRunner runner;
  runner.addTest(CppUnit::TestFactoryRegistry::getRegistry().makeTest());
  TimingListener timing;
  if (std::getenv("TRANSCODE_TEST_TIMING") != nullptr) {
    runner.eventManager().addListener(&timing);
  }
  return runner.run() ? 0 : 1;
}
