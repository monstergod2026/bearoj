#include "../judge_queue.h"
#include <cassert>
#include <future>

int main()
{
    std::promise<void> started, release;
    auto gate = release.get_future();
    int calls = 0;
    {
        bear::oj::control::JudgeQueue queue(
            [&](const std::string&, const std::string& code, Json::Value* out)
            {
                ++calls;
                if (code == "slow")
                {
                    started.set_value();
                    gate.wait();
                }
                if (code == "throw")
                    throw std::runtime_error("test");
                (*out)["result"] = code;
                return true;
            },
            1, 1, 1);

        Json::Value first, second, third, result;
        auto lookup = [&](const Json::Value& ticket)
        { return queue.Lookup(ticket["submission_id"].asString(), ticket["token"].asString(), &result); };
        auto wait_for = [&](const Json::Value& ticket, const char* state)
        {
            for (int i = 0; i < 2000; ++i)
            {
                if (lookup(ticket) && result["state"] == state)
                    return;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            assert(false && "state timeout");
        };

        assert(queue.Submit("1", "slow", &first));
        started.get_future().wait();
        assert(lookup(first) && result["state"] == "RUNNING");
        assert(!queue.Lookup(first["submission_id"].asString(), "wrong", &result));
        assert(queue.Submit("1", "throw", &second));
        assert(lookup(second) && result["state"] == "PENDING");
        assert(!queue.Submit("1", "overflow", &third));
        release.set_value();
        wait_for(second, "FAILED");
        assert(result["code"] == -4);
        assert(!lookup(first));
        assert(queue.Submit("1", "next", &third));
        wait_for(third, "FINISHED");
        assert(result["result"] == "next");
        assert(queue.Submit("1", "drain", &first));
    }
    assert(calls == 4);
}
