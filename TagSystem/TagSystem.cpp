#include <iostream>
#include <unordered_map>
#include <vector>
#include <fstream>
#include <mutex>
#include <thread>
#include <chrono>
#include <atomic>
#include <queue>
#include <random>
#include <set>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace std;
using namespace chrono;

// Типы
enum class Role { OPERATOR, ADMIN };

struct Tag {
    string val;
    string nodeId;
    int ns;
    bool changed;
};

struct Update {
    int id;
    string val;
    string nodeId;
    int ns;
    milliseconds time;
};

// Сервис тегов
class TagService {
private:
    unordered_map<int, Tag> tags;
    mutex mtx;
    atomic<bool> running{ true };
    queue<Update> queue;
    mutex qMtx;
    condition_variable cv;
    int qSize;
    mt19937 rng{ random_device{}() };
    uniform_real_distribution<float> fDist{ 0, 1000 };
    uniform_int_distribution<int> iDist{ 0, 10000 };

    void simulate(int id, int interval) {
        while (running) {
            this_thread::sleep_for(milliseconds(interval));
            bool changed = false;
            {
                lock_guard<mutex> lock(mtx);
                auto& t = tags[id];
                string old = t.val;
                if (t.val.find('.') != string::npos) {
                    t.val = to_string(fDist(rng)).substr(0, 8);
                }
                else {
                    t.val = to_string(iDist(rng));
                }
                if (old != t.val) {
                    t.changed = true;
                    changed = true;
                }
            }
            if (changed) {
                unique_lock<mutex> lock(qMtx);
                cv.wait(lock, [this] { return queue.size() < qSize; });
                Update u{ id, tags[id].val, tags[id].nodeId, tags[id].ns,
                         duration_cast<milliseconds>(system_clock::now().time_since_epoch()) };
                queue.push(u);
                lock.unlock();
                cv.notify_one();
            }
        }
    }

public:
    TagService(int size) : qSize(size) {
        for (int i = 0; i < 2000; i++) {
            tags[i] = { "0", "node_" + to_string(i), i % 100, false };
        }
        cout << "[TagService] 2000 tags (" << 1000 << "x50ms, " << 1000 << "x17ms)\n";
    }

    void start() {
        for (int i = 0; i < 2000; i++) {
            thread(&TagService::simulate, this, i, (i % 2 == 0) ? 50 : 17).detach();
        }
    }

    void stop() { running = false; }

    bool pop(Update& u) {
        lock_guard<mutex> lock(qMtx);
        if (queue.empty()) return false;
        u = queue.front();
        queue.pop();
        return true;
    }

    bool setTag(int id, const string& val, Role role) {
        if (role != Role::ADMIN) return false;
        lock_guard<mutex> lock(mtx);
        if (tags.find(id) == tags.end()) return false;
        if (tags[id].val != val) {
            tags[id].val = val;
            tags[id].changed = true;
            Update u{ id, val, tags[id].nodeId, tags[id].ns,
                     duration_cast<milliseconds>(system_clock::now().time_since_epoch()) };
            lock_guard<mutex> qlock(qMtx);
            queue.push(u);
        }
        return true;
    }

    string getVal(int id) {
        lock_guard<mutex> lock(mtx);
        return tags[id].val;
    }

    bool getInfo(int id, string& val, string& nodeId, int& ns) {
        lock_guard<mutex> lock(mtx);
        auto it = tags.find(id);
        if (it == tags.end()) return false;
        val = it->second.val;
        nodeId = it->second.nodeId;
        ns = it->second.ns;
        return true;
    }
};

// Архив
class Archive {
private:
    ofstream file;
    mutex mtx;
    atomic<long long> count{ 0 };
public:
    Archive(const string& name) {
        file.open(name, ios::app);
        if (file.is_open()) {
            cout << "[Archive] Opened: " << name << "\n";
        }
        else {
            cout << "[Archive] ERROR: cannot open " << name << "\n";
        }
    }

    void log(const Update& u) {
        lock_guard<mutex> lock(mtx);
        if (file.is_open()) {
            file << "t=" << u.time.count() << " id=" << u.id << " v=" << u.val
                << " n=" << u.nodeId << " ns=" << u.ns << "\n";
            count++;
        }
    }

    ~Archive() {
        cout << "[Archive] " << count << " records written\n";
        if (file.is_open()) file.close();
    }
};

// Сервис отображения
class DisplayService {
private:
    struct Screen {
        int id;
        set<int> tags;
        unordered_map<int, string> cache;
    };
    vector<Screen> screens;
    TagService& ts;
    Archive& ar;
    Role role;
    atomic<bool> running{ true };
    atomic<long long> total{ 0 };
    int cycle{ 0 };
    const int REFRESH_MS = 250;

    void update(Screen& s) {
        vector<Update> changes;
        for (int tid : s.tags) {
            string cur = ts.getVal(tid);
            auto it = s.cache.find(tid);
            if (it == s.cache.end() || it->second != cur) {
                string nodeId;
                int ns;
                ts.getInfo(tid, cur, nodeId, ns);
                changes.push_back({ tid, cur, nodeId, ns,
                    duration_cast<milliseconds>(system_clock::now().time_since_epoch()) });
                s.cache[tid] = cur;
            }
        }
        if (!changes.empty()) {
            total += changes.size();
            if (++cycle % 20 == 0) {
                cout << "[S" << s.id << "] " << changes.size() << " tags | Total:" << total << "\n";
            }
            for (auto& u : changes) {
                ar.log(u);
            }
        }
    }

public:
    DisplayService(TagService& t, Archive& a, Role r) : ts(t), ar(a), role(r) {}

    void addScreen(int id, const vector<int>& tagIds) {
        if (tagIds.size() < 300 || tagIds.size() > 500) {
            cout << "[Screen " << id << "] ERROR: need 300-500 tags, got " << tagIds.size() << "\n";
            return;
        }
        screens.push_back({ id, {tagIds.begin(), tagIds.end()}, {} });
        cout << "[Screen " << id << "] Created with " << tagIds.size() << " tags\n";
    }

    void start() {
        thread([this] {
            while (running) {
                auto start = steady_clock::now();
                for (auto& s : screens) {
                    update(s);
                }
                auto elapsed = duration_cast<milliseconds>(steady_clock::now() - start);
                if (elapsed.count() < REFRESH_MS) {
                    this_thread::sleep_for(milliseconds(REFRESH_MS - elapsed.count()));
                }
            }
            }).detach();
    }

    void stop() {
        running = false;
        cout << "[DisplayService] Stopped. Total updates: " << total << "\n";
    }

    void chart(int screenId, const string& type, const vector<int>& tags, Role r) {
        cout << "[S" << screenId << "] " << (r == Role::OPERATOR ? "VIEW" : "EDIT")
            << " chart '" << type << "' (" << tags.size() << " tags)\n";
    }

    void button(int screenId, const string& btn, Role r) {
        cout << "[S" << screenId << "] " << (r == Role::OPERATOR ? "PRESS" : "CONFIG")
            << " button '" << btn << "'\n";
    }
};

// Главная функция
int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    cout << "=== TAG SYSTEM (12 screens, 400 tags each) ===\n\n";

    // Создаём сервисы
    TagService service(5000);
    Archive archive("tags_archive.txt");
    DisplayService display(service, archive, Role::ADMIN);

    // Запускаем теговый сервис
    service.start();

    // Создаём 12 экранов по 400 тегов
    cout << "\n--- Creating 12 screens ---\n";
    for (int s = 0; s < 12; s++) {
        vector<int> tags;
        int start = (s * 200) % 2000;
        for (int i = 0; i < 400; i++) {
            tags.push_back((start + i) % 2000);
        }
        display.addScreen(s + 1, tags);
    }

    // Запускаем отображение
    display.start();

    // Демонстрация
    this_thread::sleep_for(seconds(2));

    cout << "\n--- Admin changes tag 10 to 7777 ---\n";
    service.setTag(10, "7777", Role::ADMIN);

    this_thread::sleep_for(seconds(2));

    cout << "\n--- Operator views chart ---\n";
    display.chart(1, "temperature", { 10, 20, 30, 40, 50 }, Role::OPERATOR);
    display.button(1, "START", Role::OPERATOR);

    cout << "\n--- System running (10 seconds) ---\n";
    this_thread::sleep_for(seconds(10));

    // Остановка
    service.stop();
    display.stop();

    this_thread::sleep_for(seconds(1));

    cout << "\n=== DONE ===\n";
    cout << "Check file: tags_archive.txt\n";

    // Чтобы консоль не закрывалась
    cout << "\nPress Enter to exit...";
    cin.get();

    return 0;
}