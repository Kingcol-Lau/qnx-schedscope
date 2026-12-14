// qnx-schedscope: fixed-priority response-time analysis for QNX 8.0 task sets,
// plus generation of a QNX-ready C++ periodic-task skeleton.
//
// Input CSV (header required):
//   name,period_ms,wcet_ms,deadline_ms,priority
// Higher priority number = higher scheduling priority (QNX SCHED_FIFO
// convention; valid QNX SDP 8.x priorities are 1..253, and priorities above
// 63 need privilege / PROCMGR_AID_PRIORITY by default).
// Task names must be unique C identifiers ([A-Za-z_][A-Za-z0-9_]*) because
// they become function names in the generated skeleton.
//
// Usage:
//   qnx-schedscope tasks.csv [--emit-qnx out.cpp]
//
// Exit code 0 = schedulable, 2 = deadline miss predicted, 1 = usage/parse error.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

struct Task {
    std::string name;
    double period_ms;
    double wcet_ms;
    double deadline_ms;
    int priority;
    double response_ms = 0.0;
    bool ok = false;
};

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Strict numeric parsing: the whole field must be one finite number, so
// inputs like "10abc" or "1,000" are rejected instead of silently truncated.
static bool parse_double(const std::string& s, double& out) {
    std::string v = trim(s);
    if (v.empty()) return false;
    try {
        size_t used = 0;
        out = std::stod(v, &used);
        return used == v.size() && std::isfinite(out);
    } catch (...) {
        return false;
    }
}

static bool parse_int(const std::string& s, int& out) {
    std::string v = trim(s);
    if (v.empty()) return false;
    try {
        size_t used = 0;
        out = std::stoi(v, &used);
        return used == v.size();
    } catch (...) {
        return false;
    }
}

static bool valid_task_name(const std::string& name) {
    if (name.empty()) return false;
    auto first_ok = [](unsigned char c) { return std::isalpha(c) || c == '_'; };
    auto rest_ok = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
    if (!first_ok(static_cast<unsigned char>(name[0]))) return false;
    for (size_t i = 1; i < name.size(); ++i) {
        if (!rest_ok(static_cast<unsigned char>(name[i]))) return false;
    }
    return true;
}

static std::vector<std::string> split_csv_line(const std::string& line) {
    std::vector<std::string> fields;
    std::stringstream ss(line);
    std::string f;
    while (std::getline(ss, f, ',')) fields.push_back(f);
    // A trailing comma yields a final empty field that getline drops.
    if (!line.empty() && line.back() == ',') fields.push_back("");
    return fields;
}

static bool parse_csv(const std::string& path, std::vector<Task>& tasks, std::string& err) {
    std::ifstream in(path);
    if (!in) { err = "cannot open " + path; return false; }
    std::string line;
    if (!std::getline(in, line)) { err = "empty file"; return false; }
    // Tolerate a UTF-8 BOM from spreadsheet exports.
    if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
        static_cast<unsigned char>(line[1]) == 0xBB &&
        static_cast<unsigned char>(line[2]) == 0xBF) {
        line = line.substr(3);
    }
    const std::vector<std::string> expected = {
        "name", "period_ms", "wcet_ms", "deadline_ms", "priority"};
    std::vector<std::string> header = split_csv_line(line);
    bool header_ok = header.size() == expected.size();
    for (size_t i = 0; header_ok && i < expected.size(); ++i) {
        header_ok = trim(header[i]) == expected[i];
    }
    if (!header_ok) {
        err = "line 1: header must be name,period_ms,wcet_ms,deadline_ms,priority";
        return false;
    }
    int lineno = 1;
    while (std::getline(in, line)) {
        ++lineno;
        if (trim(line).empty()) continue;
        std::vector<std::string> f = split_csv_line(line);
        if (f.size() != 5) {
            err = "line " + std::to_string(lineno) + ": expected 5 fields, got " +
                  std::to_string(f.size());
            return false;
        }
        Task t;
        t.name = trim(f[0]);
        if (!valid_task_name(t.name)) {
            err = "line " + std::to_string(lineno) + ": task name '" + t.name +
                  "' must be a C identifier ([A-Za-z_][A-Za-z0-9_]*)";
            return false;
        }
        for (const auto& prev : tasks) {
            if (prev.name == t.name) {
                err = "line " + std::to_string(lineno) + ": duplicate task name '" +
                      t.name + "'";
                return false;
            }
        }
        if (!parse_double(f[1], t.period_ms) || !parse_double(f[2], t.wcet_ms) ||
            !parse_double(f[3], t.deadline_ms) || !parse_int(f[4], t.priority)) {
            err = "line " + std::to_string(lineno) + ": non-numeric field";
            return false;
        }
        if (t.period_ms <= 0 || t.wcet_ms <= 0 || t.deadline_ms <= 0) {
            err = "line " + std::to_string(lineno) + ": period/wcet/deadline must be > 0";
            return false;
        }
        if (t.priority < 1 || t.priority > 253) {
            err = "line " + std::to_string(lineno) +
                  ": priority must be in QNX SDP 8.x range 1..253";
            return false;
        }
        tasks.push_back(t);
    }
    if (tasks.empty()) { err = "no tasks"; return false; }
    return true;
}

// Classic fixed-priority response-time analysis (Audsley et al.):
// R_i = C_i + sum over higher-priority j of ceil(R_i / T_j) * C_j, iterated to fixpoint.
// Assumptions: single core, independent periodic tasks, no blocking/jitter/
// self-suspension, and distinct priorities (equal-priority tasks do not
// preempt each other under SCHED_FIFO and add no interference term here).
static void analyze(std::vector<Task>& tasks) {
    for (auto& t : tasks) {
        double r = t.wcet_ms;
        for (int iter = 0; iter < 10000; ++iter) {
            double next = t.wcet_ms;
            for (const auto& hp : tasks) {
                if (hp.priority > t.priority) {
                    next += std::ceil(r / hp.period_ms) * hp.wcet_ms;
                }
            }
            if (std::fabs(next - r) < 1e-9) { r = next; break; }
            r = next;
            if (r > t.deadline_ms * 100.0) break;  // clearly unschedulable
        }
        t.response_ms = r;
        t.ok = r <= t.deadline_ms + 1e-9;
    }
}

// Compact number formatting for generated comments/prints: 10 -> "10",
// 2.5 -> "2.5" (no silent truncation of fractional periods).
static std::string fmt(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6g", v);
    return buf;
}

static bool emit_qnx(const std::vector<Task>& tasks, const std::string& path) {
    std::ofstream out(path);
    if (!out) return false;
    double max_period_ms = 0.0;
    for (const auto& t : tasks) max_period_ms = std::max(max_period_ms, t.period_ms);
    out << "// Generated by qnx-schedscope for QNX 8.0 (QNX Everywhere / SDP 8.0).\n"
        << "// Periodic fixed-priority tasks (SCHED_FIFO). Fill in each task body.\n"
        << "// Build normally for the forever-running skeleton, or add\n"
        << "// -DSCHEDSCOPE_DEMO_CYCLES=N to print one line per cycle and exit\n"
        << "// after N cycles (used for QEMU smoke tests / CI on target).\n"
        << "#define _QNX_SOURCE\n"
        << "#ifndef SCHEDSCOPE_DEMO_CYCLES\n#define SCHEDSCOPE_DEMO_CYCLES 0\n#endif\n"
        << "#include <pthread.h>\n#include <sched.h>\n#include <time.h>\n"
        << "#include <cstdio>\n#include <cstdint>\n#include <unistd.h>\n\n"
        << "// Periods are carried in nanoseconds so fractional-ms periods\n"
        << "// (e.g. 2.5 ms) survive generation exactly.\n"
        << "static void sleep_until_period(struct timespec& next, std::int64_t period_ns) {\n"
        << "    next.tv_sec += static_cast<time_t>(period_ns / 1000000000LL);\n"
        << "    next.tv_nsec += static_cast<long>(period_ns % 1000000000LL);\n"
        << "    while (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; ++next.tv_sec; }\n"
        << "    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);\n}\n\n";
    for (const auto& t : tasks) {
        std::int64_t period_ns = static_cast<std::int64_t>(std::llround(t.period_ms * 1e6));
        if (period_ns < 1) period_ns = 1;
        out << "// " << t.name << ": period " << fmt(t.period_ms) << " ms, WCET "
            << fmt(t.wcet_ms) << " ms, deadline " << fmt(t.deadline_ms)
            << " ms, priority " << t.priority
            << ", worst-case response " << fmt(t.response_ms) << " ms ("
            << (t.ok ? "schedulable" : "DEADLINE MISS PREDICTED") << ")\n"
            << "static void* task_" << t.name << "(void*) {\n"
            << "    struct timespec next; clock_gettime(CLOCK_MONOTONIC, &next);\n"
            << "    for (int cycle = 0; SCHEDSCOPE_DEMO_CYCLES == 0 || cycle < SCHEDSCOPE_DEMO_CYCLES; ++cycle) {\n"
            << "        // TODO: " << t.name << " work, budget " << fmt(t.wcet_ms) << " ms\n"
            << "#if SCHEDSCOPE_DEMO_CYCLES > 0\n"
            << "        std::printf(\"[" << t.name << "] cycle %d prio " << t.priority
            << " period " << fmt(t.period_ms) << " ms\\n\", cycle);\n"
            << "        std::fflush(stdout);\n"
            << "#endif\n"
            << "        sleep_until_period(next, " << period_ns << "LL);\n"
            << "    }\n    return nullptr;\n}\n\n";
    }
    out << "int main() {\n"
        << "    std::printf(\"qnx-schedscope skeleton: " << tasks.size()
        << " SCHED_FIFO tasks starting\\n\");\n    std::fflush(stdout);\n";
    for (const auto& t : tasks) {
        out << "    { pthread_attr_t attr; pthread_attr_init(&attr);\n"
            << "      pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);\n"
            << "      pthread_attr_setschedpolicy(&attr, SCHED_FIFO);\n"
            << "      struct sched_param sp{}; sp.sched_priority = " << t.priority << ";\n"
            << "      pthread_attr_setschedparam(&attr, &sp);\n"
            << "      pthread_t th; int rc = pthread_create(&th, &attr, task_" << t.name << ", nullptr);\n"
            << "      pthread_attr_destroy(&attr);\n"
            << "      if (rc != 0) { std::printf(\"pthread_create(" << t.name
            << ") failed: %d\\n\", rc); return 1; } }\n";
    }
    out << "#if SCHEDSCOPE_DEMO_CYCLES > 0\n"
        << "    // Wait for the slowest task to finish its demo cycles, plus margin.\n"
        << "    struct timespec wait_ts{};\n"
        << "    wait_ts.tv_sec = static_cast<time_t>(\n"
        << "        (SCHEDSCOPE_DEMO_CYCLES * " << fmt(max_period_ms) << ") / 1000.0) + 2;\n"
        << "    nanosleep(&wait_ts, nullptr);\n"
        << "    std::printf(\"qnx-schedscope skeleton: demo complete (%d cycles)\\n\", SCHEDSCOPE_DEMO_CYCLES);\n"
        << "#else\n"
        << "    pause();\n"
        << "#endif\n"
        << "    return 0;\n}\n";
    return static_cast<bool>(out);
}

int main(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h") {
        std::cerr << "usage: qnx-schedscope tasks.csv [--emit-qnx out.cpp]\n";
        return argc < 2 ? 1 : 0;
    }
    std::string emit_path;
    for (int i = 2; i < argc; ++i) {
        if (std::string(argv[i]) == "--emit-qnx" && i + 1 < argc && emit_path.empty()) {
            emit_path = argv[++i];
        } else {
            std::cerr << "error: unknown or incomplete argument '" << argv[i] << "'\n"
                      << "usage: qnx-schedscope tasks.csv [--emit-qnx out.cpp]\n";
            return 1;
        }
    }
    std::vector<Task> tasks;
    std::string err;
    if (!parse_csv(argv[1], tasks, err)) {
        std::cerr << "error: " << err << "\n";
        return 1;
    }
    for (size_t i = 0; i < tasks.size(); ++i) {
        for (size_t j = i + 1; j < tasks.size(); ++j) {
            if (tasks[i].priority == tasks[j].priority) {
                std::cerr << "warning: tasks '" << tasks[i].name << "' and '"
                          << tasks[j].name << "' share priority " << tasks[i].priority
                          << "; analysis adds no equal-priority blocking term "
                             "(distinct priorities recommended)\n";
            }
        }
        if (tasks[i].priority > 63) {
            std::cerr << "note: task '" << tasks[i].name << "' priority "
                      << tasks[i].priority
                      << " is above the default unprivileged QNX limit (63); "
                         "the generated skeleton needs privilege / "
                         "PROCMGR_AID_PRIORITY on target\n";
        }
    }
    analyze(tasks);
    std::sort(tasks.begin(), tasks.end(),
              [](const Task& a, const Task& b) { return a.priority > b.priority; });

    double util = 0.0;
    bool all_ok = true;
    std::printf("%-16s %6s %10s %10s %10s %10s  %s\n",
                "task", "prio", "period", "wcet", "deadline", "response", "verdict");
    for (const auto& t : tasks) {
        util += t.wcet_ms / t.period_ms;
        all_ok = all_ok && t.ok;
        std::printf("%-16s %6d %10.2f %10.2f %10.2f %10.2f  %s\n",
                    t.name.c_str(), t.priority, t.period_ms, t.wcet_ms,
                    t.deadline_ms, t.response_ms, t.ok ? "OK" : "MISS");
    }
    std::printf("total utilization: %.1f%%\n", util * 100.0);
    std::printf("verdict: %s\n", all_ok ? "SCHEDULABLE" : "NOT SCHEDULABLE");

    if (!emit_path.empty()) {
        if (!emit_qnx(tasks, emit_path)) {
            std::cerr << "error: cannot write " << emit_path << "\n";
            return 1;
        }
        std::printf("QNX skeleton written to %s\n", emit_path.c_str());
    }
    return all_ok ? 0 : 2;
}
