// cyc_bug_upload.cpp - the thread that sends saved bug reports, and what is still to go (cyc_bug_upload.h).
#include "cyc_bug_upload.h"

#include "cyc_bug_report.h"
#include "cyc_diagnostics.h"
#include "cyc_host_extras.h"
#include "cyc_session.h"
#include "recomp_diagnostics/session_c.h"

#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
constexpr size_t MOST = size_t{60} << 20;      // the other side takes 64 MB
constexpr const char *WAITING = "not-sent", *PACKED = "upload.tmp";
#ifdef __ANDROID__
constexpr auto PATIENCE = std::chrono::milliseconds(500);      // the system waits a second for the program's end
#else
constexpr auto PATIENCE = std::chrono::seconds(20);            // the window is gone by then
#endif

struct Job { std::string folder; bool told; };
struct News { int what; std::string text; };
std::mutex lock;
std::condition_variable idle;
std::deque<Job> jobs;
std::deque<News> news;
SDL_Thread *thread;
bool working, stopping, told_now;              // told_now: the one on its way is this run's
std::string home;

fs::path in(const std::string &folder, const char *name) { return fs::u8path(folder) / name; }
void put(const fs::path &p, const std::string &text) { std::ofstream(p, std::ios::binary | std::ios::trunc) << text; }
void drop(const fs::path &p) { std::error_code ignored; fs::remove(p, ignored); }

// 1 arrived, 2 later, 3 refused
int deliver(const std::string &folder, std::string &text) {
    const CycHostExtras *x = cyc_session_extras();
    const fs::path zip = in(folder, PACKED);
    const std::string path = folder + "/" + PACKED;
    char err[300] = "", answer[128] = "";
    if (!cyc_bug_pack(folder.c_str(), path.c_str(), home.c_str(), MOST, err, sizeof(err))) {
        text = err;
        return 2;
    }
    const int status = x->post_bug_report(x->ctx, path.c_str(), answer, sizeof(answer));
    drop(zip);
    if (status == 200) {
        for (const char *c = answer; (*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || *c == '-'; ++c) text += *c;
        char when[40] = "";
        const std::time_t now = std::time(nullptr);
        if (const std::tm *tm = std::localtime(&now)) std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", tm);
        put(in(folder, "sent.txt"), std::string("Sent ") + when + (text.empty() ? "" : " as " + text) + "\n");
        drop(in(folder, WAITING));
        return 1;
    }
    text = status > 0 ? "answer " + std::to_string(status) : status == 0 ? "no answer" : "nothing to send it with";
    if (status == 411 || status == 413 || status == 422) {      // it will be no other the next time
        put(in(folder, "refused.txt"), text + "\n");
        drop(in(folder, WAITING));
        return 3;
    }
    return 2;
}

int SDLCALL run(void *) {
    std::unique_lock<std::mutex> hold(lock);
    while (!jobs.empty() && !stopping) {
        const Job job = jobs.front();
        jobs.pop_front();
        told_now = job.told;
        hold.unlock();
        std::string text;
        int what = 2;
        try { what = deliver(job.folder, text); } catch (const std::exception &e) { text = e.what(); }
        std::printf("[bug report] %s: %s %s\n", what == 1 ? "sent" : what == 2 ? "not sent" : "refused", job.folder.c_str(), text.c_str());
        std::fflush(stdout);
        hold.lock();
        if (job.told) news.push_back({what, text});
        // one report found no way: those of earlier runs would not either
        if (what == 2) jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [](const Job &j) { return !j.told; }), jobs.end());
    }
    working = told_now = false;
    idle.notify_all();
    return 0;
}

void start(std::unique_lock<std::mutex> &hold) {
    if (working || jobs.empty()) return;
    if (thread) {                              // the last one is at its end
        SDL_Thread *old = thread;
        thread = nullptr;
        hold.unlock();
        SDL_WaitThread(old, nullptr);
        hold.lock();
    }
    working = true;
    thread = SDL_CreateThread(run, "bug report", nullptr);
    if (!thread) { working = false; jobs.clear(); news.push_back({2, "no thread"}); }
}
}  // namespace

extern "C" bool cyc_bug_upload_available(void) {
    const CycHostExtras *x = cyc_session_extras();
    return x && x->post_bug_report;
}

extern "C" void cyc_bug_upload_init(void) {
    if (!cyc_bug_upload_available()) return;
    char text[1100];
#ifdef _WIN32
    home = recomp_diag_getenv("USERPROFILE", text, sizeof(text)) ? text : "";
#elif defined(__ANDROID__)
    home.clear();  // the app's own folder ".../files": no name in it, and "files" is in every path
#else
    home = recomp_diag_getenv("HOME", text, sizeof(text)) ? text : "";
#endif
    std::vector<std::string> waiting;
    if (cyc_bug_folder(false, text, sizeof(text))) {
        try {
            const auto old = fs::file_time_type::clock::now() - std::chrono::hours(24 * 30);
            for (const auto &d : fs::directory_iterator(fs::u8path(text))) {
                const fs::path mark = d.path() / WAITING;
                if (!fs::is_regular_file(mark)) continue;
                const auto name = d.path().filename().u8string();
                if (fs::last_write_time(mark) < old) drop(mark);
                else waiting.push_back(std::string(text) + "/" + std::string(name.begin(), name.end()));
            }
        } catch (const std::exception &e) { cyc_diagnostics_note("[bug report] cannot look for unsent ones: %s", e.what()); }
    }
    std::sort(waiting.begin(), waiting.end());
    std::unique_lock<std::mutex> hold(lock);
    stopping = false;
    for (const std::string &w : waiting) jobs.push_back({w, false});
    start(hold);
}

extern "C" void cyc_bug_upload_send(const char *folder) {
    if (!cyc_bug_upload_available()) return;
    put(in(folder, WAITING), "This report is still to be sent. Delete this file to keep it here.\n");
    std::unique_lock<std::mutex> hold(lock);
    jobs.push_front({folder, true});
    start(hold);
}

extern "C" int cyc_bug_upload_result(char *text, size_t n) {
    std::lock_guard<std::mutex> hold(lock);
    if (news.empty()) return 0;
    const News first = news.front();
    news.pop_front();
    std::snprintf(text, n, "%s", first.text.c_str());
    return first.what;
}

extern "C" void cyc_bug_upload_shutdown(void) {
    std::unique_lock<std::mutex> hold(lock);
    // worth waiting for: what the player sent in this run
    jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [](const Job &j) { return !j.told; }), jobs.end());
    if (told_now || !jobs.empty()) idle.wait_for(hold, PATIENCE, [] { return !working; });
    const bool ended = !working;
    stopping = true;
    news.clear();
    SDL_Thread *t = thread;
    thread = nullptr;
    hold.unlock();
    if (!t) return;
    if (ended) SDL_WaitThread(t, nullptr);
    else SDL_DetachThread(t);                  // not-sent stays: the next start asks again
}
