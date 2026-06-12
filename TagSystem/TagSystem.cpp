// main.cpp
// Tag System with Chart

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
#include <algorithm>
#include <iomanip>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace std;
using namespace chrono;

enum class Role { OPERATOR, ADMIN };

struct Tag {
    string value;
    string nodeId;
    int namespaceId;
    bool changed;
};

struct Update {
    int tagId;
    string value;
    string nodeId;
    int namespaceId;
    long long time;
};

// CHART CLASS
class TrendChart {
private:
    struct DataPoint {
        long long timestamp;
        double value;
    };

    vector<DataPoint> history;
    int width = 60;
    int height = 15;

public:
    void addPoint(long long timeKey, double val) {
        history.push_back({ timeKey, val });
        if (history.size() > 200) {
            history.erase(history.begin());
        }
    }

    long long getCurrentTime() {
        auto now = system_clock::now();
        auto duration = now.time_since_epoch();
        return duration.count() / 1000000000;
    }

    void drawChart(int year, const string& tagName) {
        if (history.empty()) {
            cout << "No data for tag " << tagName << endl;
            return;
        }

        vector<pair<long long, double>> filtered;
        long long yearStart = year * 100;
        long long yearEnd = yearStart + 100;

        for (const auto& p : history) {
            if (p.timestamp >= yearStart && p.timestamp <= yearEnd) {
                filtered.push_back({ p.timestamp, p.value });
            }
        }

        if (filtered.empty()) {
            cout << "No data for year " << year << endl;
            return;
        }

        double minVal = filtered[0].second;
        double maxVal = filtered[0].second;
        for (const auto& p : filtered) {
            if (p.second < minVal) minVal = p.second;
            if (p.second > maxVal) maxVal = p.second;
        }

        if (minVal == maxVal) {
            minVal = minVal - 1;
            maxVal = maxVal + 1;
        }

        cout << "\n===== CHART FOR TAG " << tagName << " YEAR " << year << " =====" << endl;
        cout << "Min: " << minVal << " | Max: " << maxVal << endl;
        cout << string(width, '-') << endl;

        for (int row = 0; row < height; row++) {
            double threshold = maxVal - (row + 1) * (maxVal - minVal) / height;
            cout << setw(6) << fixed << setprecision(0) << threshold << " |";

            for (size_t col = 0; col < filtered.size(); col++) {
                if (filtered[col].second >= threshold) {
                    cout << "#";
                }
                else {
                    cout << " ";
                }
            }
            cout << endl;
        }

        cout << string(width, '-') << endl;
        cout << "     0   10   20   30   40   50   60 (time intervals)" << endl;
    }

    void drawRecent(int secondsCount, const string& tagName) {
        if (history.empty()) {
            cout << "No data for tag " << tagName << endl;
            return;
        }

        long long now = getCurrentTime();
        long long limit = now - secondsCount;

        vector<pair<long long, double>> filtered;
        for (const auto& p : history) {
            if (p.timestamp >= limit) {
                filtered.push_back({ p.timestamp, p.value });
            }
        }

        if (filtered.empty()) {
            cout << "No data for last " << secondsCount << " seconds" << endl;
            return;
        }

        double minVal = filtered[0].second;
        double maxVal = filtered[0].second;
        for (const auto& p : filtered) {
            if (p.second < minVal) minVal = p.second;
            if (p.second > maxVal) maxVal = p.second;
        }

        if (minVal == maxVal) {
            minVal = minVal - 1;
            maxVal = maxVal + 1;
        }

        cout << "\n===== CHART FOR TAG " << tagName << " LAST " << secondsCount << " SEC =====" << endl;
        cout << "Min: " << minVal << " | Max: " << maxVal << endl;
        cout << string(width, '-') << endl;

        for (int row = 0; row < height; row++) {
            double threshold = maxVal - (row + 1) * (maxVal - minVal) / height;
            cout << setw(6) << fixed << setprecision(0) << threshold << " |";

            for (size_t col = 0; col < filtered.size(); col++) {
                if (filtered[col].second >= threshold) {
                    cout << "#";
                }
                else {
                    cout << " ";
                }
            }
            cout << endl;
        }

        cout << string(width, '-') << endl;
        cout << "     0   10   20   30   40   50   60 (time intervals)" << endl;
    }
};

// TAG SERVICE
class TagService {
private:
    unordered_map<int, Tag> tags;
    mutex mtx;
    atomic<bool> running{ true };
    queue<Update> updateQueue;
    mutex qMtx;
    condition_variable cv;
    int queueSize;
    mt19937 rng{ random_device{}() };
    uniform_real_distribution<float> fDist{ 0, 1000 };
    uniform_int_distribution<int> iDist{ 0, 10000 };

    TrendChart* chart = nullptr;
    int chartTagId = -1;

    long long getCurrentTimeSec() {
        auto now = system_clock::now();
        auto duration = now.time_since_epoch();
        return duration.count() / 1000000000;
    }

    void simulate(int id, int intervalMs) {
        while (running) {
            this_thread::sleep_for(milliseconds(intervalMs));
            bool valueChanged = false;
            double newValDouble = 0;
            {
                lock_guard<mutex> lock(mtx);
                auto& t = tags[id];
                string oldValue = t.value;
                if (t.value.find('.') != string::npos) {
                    float newVal = fDist(rng);
                    t.value = to_string(newVal);
                    newValDouble = newVal;
                }
                else {
                    int newVal = iDist(rng);
                    t.value = to_string(newVal);
                    newValDouble = newVal;
                }
                if (oldValue != t.value) {
                    t.changed = true;
                    valueChanged = true;
                }
            }

            if (chart != nullptr && chartTagId == id && valueChanged) {
                long long now = getCurrentTimeSec();
                chart->addPoint(now, newValDouble);
            }

            if (valueChanged) {
                unique_lock<mutex> lock(qMtx);
                cv.wait(lock, [this] { return updateQueue.size() < queueSize; });
                Update u;
                u.tagId = id;
                u.value = tags[id].value;
                u.nodeId = tags[id].nodeId;
                u.namespaceId = tags[id].namespaceId;
                u.time = getCurrentTimeSec();
                updateQueue.push(u);
                lock.unlock();
                cv.notify_one();
            }
        }
    }

public:
    TagService(int size) : queueSize(size) {
        for (int i = 0; i < 2000; i++) {
            Tag t;
            t.value = "0";
            t.nodeId = "node_" + to_string(i);
            t.namespaceId = i % 100;
            t.changed = false;
            tags[i] = t;
        }
        cout << "[TagService] Created 2000 tags" << endl;
        cout << "  - 1000 tags at 50ms (even)" << endl;
        cout << "  - 1000 tags at 17ms (odd)" << endl;
    }

    void start() {
        for (int i = 0; i < 2000; i++) {
            int interval = (i % 2 == 0) ? 50 : 17;
            thread(&TagService::simulate, this, i, interval).detach();
        }
    }

    void stop() { running = false; }

    void attachChart(TrendChart* c, int tagId) {
        chart = c;
        chartTagId = tagId;
    }

    bool setTagValue(int id, const string& val, Role role) {
        if (role != Role::ADMIN) return false;
        lock_guard<mutex> lock(mtx);
        if (tags.find(id) == tags.end()) return false;
        if (tags[id].value != val) {
            tags[id].value = val;
            tags[id].changed = true;
            Update u;
            u.tagId = id;
            u.value = val;
            u.nodeId = tags[id].nodeId;
            u.namespaceId = tags[id].namespaceId;
            u.time = getCurrentTimeSec();
            lock_guard<mutex> qlock(qMtx);
            updateQueue.push(u);
        }
        return true;
    }

    string getTagValue(int id) {
        lock_guard<mutex> lock(mtx);
        return tags[id].value;
    }

    bool getTagInfo(int id, string& val, string& nodeId, int& ns) {
        lock_guard<mutex> lock(mtx);
        auto it = tags.find(id);
        if (it == tags.end()) return false;
        val = it->second.value;
        nodeId = it->second.nodeId;
        ns = it->second.namespaceId;
        return true;
    }
};

// ARCHIVE
class Archive {
private:
    ofstream file;
    mutex mtx;
    atomic<long long> recordCount{ 0 };
public:
    Archive(const string& filename) {
        file.open(filename, ios::app);
        if (file.is_open()) {
            cout << "[Archive] Opened: " << filename << " (append mode)" << endl;
        }
    }

    void log(const Update& u) {
        lock_guard<mutex> lock(mtx);
        if (file.is_open()) {
            file << "time=" << u.time
                << " tagId=" << u.tagId
                << " value=" << u.value
                << " nodeId=" << u.nodeId
                << " namespace=" << u.namespaceId << endl;
            recordCount++;
        }
    }

    ~Archive() {
        cout << "[Archive] Total records: " << recordCount << endl;
        if (file.is_open()) file.close();
    }
};

// DISPLAY SERVICE
class DisplayService {
private:
    struct Screen {
        int id;
        set<int> subscribedTags;
        unordered_map<int, string> cache;
    };
    vector<Screen> screens;
    TagService& tagService;
    Archive& archive;
    Role currentRole;
    atomic<bool> running{ true };
    atomic<long long> totalUpdates{ 0 };
    int cycleCounter{ 0 };
    const int REFRESH_INTERVAL_MS = 250;

    long long getCurrentTimeSec() {
        auto now = system_clock::now();
        auto duration = now.time_since_epoch();
        return duration.count() / 1000000000;
    }

    void updateScreen(Screen& screen) {
        vector<Update> changes;
        for (int tagId : screen.subscribedTags) {
            string currentValue = tagService.getTagValue(tagId);
            auto it = screen.cache.find(tagId);
            if (it == screen.cache.end() || it->second != currentValue) {
                string nodeId;
                int namespaceId;
                tagService.getTagInfo(tagId, currentValue, nodeId, namespaceId);
                Update u;
                u.tagId = tagId;
                u.value = currentValue;
                u.nodeId = nodeId;
                u.namespaceId = namespaceId;
                u.time = getCurrentTimeSec();
                changes.push_back(u);
                screen.cache[tagId] = currentValue;
            }
        }
        if (!changes.empty()) {
            totalUpdates += changes.size();
            if (++cycleCounter % 20 == 0) {
                cout << "[Screen " << screen.id << "] changed " << changes.size()
                    << " tags | Total: " << totalUpdates << endl;
            }
            for (const auto& u : changes) {
                archive.log(u);
            }
        }
    }

public:
    DisplayService(TagService& ts, Archive& ar, Role role)
        : tagService(ts), archive(ar), currentRole(role) {
    }

    void addScreen(int id, const vector<int>& tagIds) {
        if (tagIds.size() < 300 || tagIds.size() > 500) {
            cout << "[Screen " << id << "] ERROR: need 300-500 tags" << endl;
            return;
        }
        Screen s;
        s.id = id;
        s.subscribedTags.insert(tagIds.begin(), tagIds.end());
        screens.push_back(s);
        cout << "[Screen " << id << "] created, tags: " << tagIds.size() << endl;
    }

    void start() {
        thread([this]() {
            while (running) {
                auto startTime = steady_clock::now();
                for (auto& screen : screens) {
                    updateScreen(screen);
                }
                auto elapsed = duration_cast<milliseconds>(steady_clock::now() - startTime);
                if (elapsed.count() < REFRESH_INTERVAL_MS) {
                    this_thread::sleep_for(milliseconds(REFRESH_INTERVAL_MS - elapsed.count()));
                }
            }
            }).detach();
    }

    void stop() {
        running = false;
        cout << "[DisplayService] Stopped. Total updates: " << totalUpdates << endl;
    }

    void showChart(int screenId, const string& type, const vector<int>& tags, Role role) {
        cout << "[Screen " << screenId << "] "
            << (role == Role::OPERATOR ? "VIEW" : "CONFIG")
            << " chart '" << type << "' (" << tags.size() << " tags)" << endl;
    }

    void pressButton(int screenId, const string& buttonName, Role role) {
        cout << "[Screen " << screenId << "] "
            << (role == Role::OPERATOR ? "PRESS" : "CONFIGURE")
            << " button '" << buttonName << "'" << endl;
    }
};

// MAIN FUNCTION
int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    cout << "TAG SYSTEM WITH CHART" << endl << endl;

    const int QUEUE_SIZE = 5000;

    TagService tagService(QUEUE_SIZE);
    Archive archive("tags_archive.txt");
    DisplayService display(tagService, archive, Role::ADMIN);

    TrendChart chart;
    tagService.attachChart(&chart, 10);

    tagService.start();

    cout << endl << "Creating screens:" << endl;
    for (int s = 0; s < 12; s++) {
        vector<int> tags;
        int startTag = (s * 200) % 2000;
        for (int i = 0; i < 400; i++) {
            tags.push_back((startTag + i) % 2000);
        }
        display.addScreen(s + 1, tags);
    }

    display.start();

    cout << endl << "Collecting chart data (5 seconds)..." << endl;
    this_thread::sleep_for(seconds(5));

    cout << endl << "CHART DEMONSTRATION" << endl;

    int year;
    cout << "Enter year (e.g. 15 for 2015): ";
    cin >> year;

    chart.drawChart(year, "Tag_10");

    cout << endl << "Show chart for last 10 seconds? (1-yes / 0-no): ";
    int answer;
    cin >> answer;

    if (answer == 1) {
        chart.drawRecent(10, "Tag_10");
    }

    cout << endl << "System running for 5 more seconds..." << endl;
    this_thread::sleep_for(seconds(5));

    cout << endl << "[Admin] Changing tag 10 to 7777" << endl;
    tagService.setTagValue(10, "7777", Role::ADMIN);

    this_thread::sleep_for(seconds(3));

    cout << endl << "Chart after change (last 5 seconds):" << endl;
    chart.drawRecent(5, "Tag_10");

    tagService.stop();
    display.stop();

    this_thread::sleep_for(seconds(1));

    cout << endl << "WORK COMPLETED" << endl;
    cout << "Check file: tags_archive.txt" << endl;

    return 0;
}
