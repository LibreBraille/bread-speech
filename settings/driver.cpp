extern "C" int fixture_run(const char *);
int main(int argc, char **argv) { return fixture_run(argc > 1 ? argv[1] : "root"); }
