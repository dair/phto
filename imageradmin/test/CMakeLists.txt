# Test CMakeLists for imageradmin — shell test only; no separate executable needed.
# The parent CMakeLists.txt registers the shell test via configure_file + add_test.

set_tests_properties(imageradmin_cli_tests PROPERTIES
    SKIP_RETURN_CODE 77 LABELS "e2e;regression")
