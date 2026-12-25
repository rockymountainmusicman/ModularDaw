#pragma once

// Modular DAW by uFx Audio: the compiled graph and the real-time engine (JUCE-free).
//
// Message thread: edit engine.graph(), then commit(). commit() compiles a Plan (run order, one buffer per output port,
// a delay line per cable that needs lining up) and posts it. The audio thread picks the new plan up at the start of its
// next block and hands the old one back; collectGarbage() on the message thread frees it, so nothing is ever allocated
// or freed on the audio thread, and a node removed from the graph is destroyed on the message thread too.
//
// Device channels: the DeviceInput node has one output port per device input channel (mono, sent to both sides, as a
// console's mic / line inputs are). The DeviceOutput node has one input port per stereo pair of device outputs.
#include "Graph.h"

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#if defined (_WIN32)
 // two kernel32 calls, declared here so the engine headers don't pull in <windows.h>
 extern "C" __declspec(dllimport) void* __stdcall GetCurrentThread();
 extern "C" __declspec(dllimport) int __stdcall SetThreadPriority (void* thread, int priority);
#elif defined (__APPLE__) || defined (__linux__)
 #include <pthread.h>
 #include <sched.h>
#endif
#if defined (__SSE__) || defined (_M_X64) || defined (_M_IX86)
 #include <xmmintrin.h>
 #define MDAW_X86 1
#endif

namespace mdaw
{
    // in-place delay of a fixed number of samples (0 = a wire)
    struct DelayLine
    {
        std::vector<float> l, r;
        int len = 0, pos = 0;

        void init (int samples)
        {
            len = std::max (0, samples); pos = 0;
            l.assign ((size_t) std::max (1, len), 0.0f);
            r.assign ((size_t) std::max (1, len), 0.0f);
        }

        void process (float* L, float* R, int n)
        {
            if (len == 0) return;
            for (int i = 0; i < n; ++i)
            {
                const float a = l[(size_t) pos], b = r[(size_t) pos];
                l[(size_t) pos] = L[i]; r[(size_t) pos] = R[i];
                L[i] = a; R[i] = b;
                if (++pos == len) pos = 0;
            }
        }
    };

    class DeviceInput final : public Processor
    {
    public:
        explicit DeviceInput (int channels) : chans (channels) {}
        int numInputs() const override  { return 0; }
        int numOutputs() const override { return chans; }
        void process (const StereoBuf*, StereoBuf*, int) override {}   // the engine fills the ports
    private:
        int chans;
    };

    class DeviceOutput final : public Processor
    {
    public:
        explicit DeviceOutput (int stereoPairs) : pairs (stereoPairs) {}
        int numInputs() const override  { return pairs; }
        int numOutputs() const override { return 0; }
        void process (const StereoBuf*, StereoBuf*, int) override {}   // the engine reads the ports
    private:
        int pairs;
    };

    struct Plan
    {
        struct Feed { int srcBuf = -1; float gain = 1.0f; int delay = -1; };
        struct Step
        {
            Processor* proc = nullptr;
            int node = -1;
            std::vector<std::vector<Feed>> feeds;   // per input port
            std::vector<int> inSum;                 // per input port: a summing buffer, or -1 = read a source directly
            std::vector<int> inDirect;              // per input port: the source buffer read directly (-1 = silence)
            std::vector<int> outBuf;                // per output port
            int latency = 0;
            int bypassDelay = -1;
            std::vector<StereoBuf> in, out;         // filled per block
        };

        std::vector<std::shared_ptr<Processor>> keep;   // the plan keeps its processors alive
        std::vector<Step> steps;
        std::vector<std::vector<float>> bufs;           // each holds L then R, kMaxBlock each
        std::vector<DelayLine> delays;
        std::vector<int> scratch;                       // one scratch buffer per thread that runs steps
        int silence = -1;
        std::vector<std::vector<int>> levels;           // steps grouped so that each group only reads earlier groups
        int inputStep = -1, outputStep = -1;
        int latency = 0;                                // device in to device out, samples

        StereoBuf buf (int i)
        {
            auto& b = bufs[(size_t) i];
            return { b.data(), b.data() + kMaxBlock };
        }
    };

    class Engine
    {
    public:
        Engine (int deviceInputs, int deviceOutputPairs)
        {
            inNode = g.add (std::make_shared<DeviceInput> (deviceInputs), "Device in");
            outNode = g.add (std::make_shared<DeviceOutput> (deviceOutputPairs), "Device out");
        }

        ~Engine()
        {
            stopWorkers();
            collectGarbage();
            delete pending.exchange (nullptr);
            delete active;
        }

        // message thread, with audio stopped: how many threads run the graph (1 = the audio thread alone).
        // Commit afterwards. Channels and buses that do not depend on each other then run at the same time.
        void setThreads (int n)
        {
            n = std::clamp (n, 1, 16);
            if (n == threads) return;
            stopWorkers();
            threads = n;
            quit = false;
            for (int i = 1; i < n; ++i) workers.emplace_back ([this, i] { workerLoop (i); });
        }

        int numThreads() const { return threads; }

        // a sensible default: half the cores, leaving room for the screen, plugins' own threads and the system
        static int suggestedThreads()
        {
            const unsigned hw = std::thread::hardware_concurrency();
            return std::clamp ((int) (hw / 2), 1, 8);
        }

        Graph& graph() { return g; }
        int inputNode() const  { return inNode; }
        int outputNode() const { return outNode; }

        // message thread, with audio stopped (or before it starts)
        void prepare (double sampleRate, int maxBlock)
        {
            sr = sampleRate; block = std::min (maxBlock, kMaxBlock);
            for (int i = 0; i < g.size(); ++i) if (auto* p = g.get (i)) p->prepare (sr, block);
            prepared = true;
        }

        // adds a node and prepares it if the engine is running
        int add (std::shared_ptr<Processor> p, std::string name)
        {
            if (prepared) p->prepare (sr, block);
            return g.add (std::move (p), std::move (name));
        }

        // message thread: compile the graph as it is and post it to the audio thread
        void commit()
        {
            collectGarbage();
            Plan* p = compile();
            publishedLatency.store (p->latency);
            delete pending.exchange (p);   // a plan the audio thread never picked up is not in use
        }

        // message thread: frees plans the audio thread has finished with
        void collectGarbage()
        {
            while (Plan* p = retired.pop()) delete p;
        }

        int latency() const { return publishedLatency.load(); }

        // audio thread. in: numIn device input channels; out: numOut device output channels (pairs: 0+1, 2+3 ...)
        void process (const float* const* in, int numIn, float* const* out, int numOut, int n)
        {
            if (Plan* p = pending.exchange (nullptr))
            {
                if (active == nullptr || retired.push (active)) active = p;
                else
                {
                    // the hand-back ring is full (the message thread has not collected for 64 swaps): try again next
                    // block. If a newer plan arrived meanwhile, this one is dropped rather than freed here.
                    Plan* none = nullptr;
                    pending.compare_exchange_strong (none, p);
                }
            }

            for (int c = 0; c < numOut; ++c) if (out[c] != nullptr) std::memset (out[c], 0, sizeof (float) * (size_t) n);
            if (active == nullptr) return;
            noDenormals();

            for (int done = 0; done < n;)
            {
                const int m = std::min (kMaxBlock, n - done);
                run (*active, in, numIn, out, numOut, done, m);
                done += m;
            }
        }

    private:
        struct Args
        {
            Plan* plan = nullptr;
            const float* const* in = nullptr; int numIn = 0;
            float* const* out = nullptr; int numOut = 0;
            int offset = 0, n = 0;
        };

        Graph g;
        int inNode = -1, outNode = -1;

        // worker threads: the audio thread publishes one level at a time; everyone takes steps from it by ticket
        int threads = 1;
        std::vector<std::thread> workers;
        std::atomic<bool> quit { false };
        std::atomic<uint64_t> gen { 0 };
        std::atomic<uint64_t> jobNext { 0 };   // generation << 32 | next step of the level
        std::atomic<int> jobDone { 0 };
        uint64_t jobGen = 0;
        Args jobArgs;
        const std::vector<int>* jobSteps = nullptr;
        std::atomic<int> jobTotal { 0 };
        std::mutex sleepMutex;
        std::condition_variable sleepCv;
        std::atomic<int> sleepers { 0 };

        static void cpuRelax()
        {
           #if MDAW_X86
            _mm_pause();
           #else
            std::this_thread::yield();
           #endif
        }

        static void noDenormals()
        {
           #if MDAW_X86
            _mm_setcsr (_mm_getcsr() | 0x8040);   // flush denormals to zero (FTZ + DAZ): tails of filters and envelopes stay fast
           #endif
        }

        // takes steps of generation g until the level is used up. A ticket is only taken if it is still of generation g,
        // so a thread that arrives late never takes a step of the next level by mistake.
        void work (uint64_t want, int thread)
        {
            for (;;)
            {
                uint64_t t = jobNext.load (std::memory_order_acquire);
                for (;;)
                {
                    if ((t >> 32) != want || (int) (t & 0xffffffffu) >= jobTotal.load (std::memory_order_relaxed)) return;
                    if (jobNext.compare_exchange_weak (t, t + 1, std::memory_order_acq_rel, std::memory_order_acquire)) break;
                }
                runStep (jobArgs, (*jobSteps)[(size_t) (t & 0xffffffffu)], thread);
                jobDone.fetch_add (1, std::memory_order_release);
            }
        }

        // the workers share the audio thread's deadline, so they get the same standing with the system: on Windows
        // the highest normal priority (a preempted worker holding a heavy chain made the block late), elsewhere a
        // real-time slot where the system allows it (it quietly stays normal where it doesn't)
        static void audioPriority()
        {
           #if defined (_WIN32)
            SetThreadPriority (GetCurrentThread(), 15);   // THREAD_PRIORITY_TIME_CRITICAL
           #elif defined (__APPLE__) || defined (__linux__)
            sched_param p {}; p.sched_priority = std::max (1, sched_get_priority_max (SCHED_RR) - 10);
            pthread_setschedparam (pthread_self(), SCHED_RR, &p);
           #endif
        }

        void workerLoop (int thread)
        {
            audioPriority();
            noDenormals();
            uint64_t seen = gen.load();
            int idle = 0;
            while (! quit.load (std::memory_order_relaxed))
            {
                const uint64_t now = gen.load (std::memory_order_acquire);
                if (now != seen) { seen = now; work (now, thread); idle = 0; continue; }
                if (++idle < 20000) { cpuRelax(); continue; }      // busy: the next level comes within microseconds
                if (idle < 22000) { std::this_thread::yield(); continue; }
                // no audio for a while (stopped, or between device blocks at a large buffer): sleep briefly
                std::unique_lock<std::mutex> lk (sleepMutex);
                sleepers.fetch_add (1);
                sleepCv.wait_for (lk, std::chrono::microseconds (500), [&] { return gen.load() != seen || quit.load(); });
                sleepers.fetch_sub (1);
                idle = 20000;
            }
        }

        void stopWorkers()
        {
            quit = true;
            sleepCv.notify_all();
            for (auto& t : workers) t.join();
            workers.clear();
            threads = 1;
        }
        double sr = 48000.0;
        int block = 512;
    public:
        double sampleRate() const { return sr; }
        int blockSize() const { return block; }
    private:
        bool prepared = false;

        Plan* active = nullptr;                // audio thread only
        std::atomic<Plan*> pending { nullptr };
        std::atomic<int> publishedLatency { 0 };

        // single producer (audio thread), single consumer (message thread)
        struct Ring
        {
            static constexpr int kSize = 64;
            Plan* slot[kSize] {};
            std::atomic<int> head { 0 }, tail { 0 };
            bool push (Plan* p)
            {
                const int h = head.load (std::memory_order_relaxed), nx = (h + 1) % kSize;
                if (nx == tail.load (std::memory_order_acquire)) return false;
                slot[h] = p; head.store (nx, std::memory_order_release); return true;
            }
            Plan* pop()
            {
                const int t = tail.load (std::memory_order_relaxed);
                if (t == head.load (std::memory_order_acquire)) return nullptr;
                Plan* p = slot[t]; tail.store ((t + 1) % kSize, std::memory_order_release); return p;
            }
        } retired;

        Plan* compile() const
        {
            auto* plan = new Plan();
            auto order = g.order();
            const auto cables = g.allCables();
            const int numNodes = g.size();

            auto newBuf = [plan] { plan->bufs.emplace_back ((size_t) (2 * kMaxBlock), 0.0f); return (int) plan->bufs.size() - 1; };
            plan->silence = newBuf();
            for (int t = 0; t < threads; ++t) plan->scratch.push_back (newBuf());
            std::vector<int> levelOf ((size_t) numNodes, 0);

            std::vector<int> stepOf ((size_t) numNodes, -1), outLat ((size_t) numNodes, 0);
            std::vector<std::vector<int>> outBufOf ((size_t) numNodes);

            for (int id : order)
            {
                Processor* proc = g.get (id);
                plan->keep.push_back (g.node (id).proc);
                Plan::Step s;
                s.proc = proc; s.node = id; s.latency = std::max (0, proc->latencySamples());

                // line every input up with the most latent one
                std::vector<const Cable*> into;
                for (auto& c : cables) if (c.to.node == id && stepOf[(size_t) c.from.node] >= 0) into.push_back (&c);
                int arrival = 0;
                for (auto* c : into) arrival = std::max (arrival, outLat[(size_t) c->from.node]);

                const int nIn = proc->numInputs();
                s.feeds.resize ((size_t) nIn);
                s.inSum.assign ((size_t) nIn, -1);
                s.inDirect.assign ((size_t) nIn, plan->silence);
                for (auto* c : into)
                {
                    Plan::Feed f;
                    f.srcBuf = outBufOf[(size_t) c->from.node][(size_t) c->from.port];
                    f.gain = c->gain;
                    const int d = arrival - outLat[(size_t) c->from.node];
                    if (d > 0) { plan->delays.emplace_back(); plan->delays.back().init (d); f.delay = (int) plan->delays.size() - 1; }
                    s.feeds[(size_t) c->to.port].push_back (f);
                }
                for (int p = 0; p < nIn; ++p)
                {
                    auto& fs = s.feeds[(size_t) p];
                    if (fs.size() == 1 && fs[0].delay < 0 && std::abs (fs[0].gain - 1.0f) < 1e-9f) s.inDirect[(size_t) p] = fs[0].srcBuf;
                    else if (! fs.empty()) s.inSum[(size_t) p] = newBuf();
                }

                for (int p = 0; p < proc->numOutputs(); ++p) s.outBuf.push_back (newBuf());
                outBufOf[(size_t) id] = s.outBuf;

                if (s.latency > 0 && nIn > 0 && proc->numOutputs() > 0)
                {
                    plan->delays.emplace_back(); plan->delays.back().init (s.latency);
                    s.bypassDelay = (int) plan->delays.size() - 1;
                }

                int lvl = 0;
                for (auto* c : into) lvl = std::max (lvl, levelOf[(size_t) c->from.node] + 1);
                levelOf[(size_t) id] = lvl;
                if ((int) plan->levels.size() <= lvl) plan->levels.resize ((size_t) lvl + 1);
                plan->levels[(size_t) lvl].push_back ((int) plan->steps.size());

                outLat[(size_t) id] = arrival + s.latency;
                if (id == inNode) plan->inputStep = (int) plan->steps.size();
                if (id == outNode) { plan->outputStep = (int) plan->steps.size(); plan->latency = arrival; }
                s.in.resize ((size_t) nIn);
                s.out.resize ((size_t) proc->numOutputs());
                stepOf[(size_t) id] = (int) plan->steps.size();
                plan->steps.push_back (std::move (s));
            }
            return plan;
        }

        // one block of the plan: level by level; the steps of a level run on every thread at once
        void run (Plan& plan, const float* const* in, int numIn, float* const* out, int numOut, int offset, int n)
        {
            const auto silence = plan.buf (plan.silence);
            std::memset (silence.l, 0, sizeof (float) * (size_t) n);
            std::memset (silence.r, 0, sizeof (float) * (size_t) n);
            Args a { &plan, in, numIn, out, numOut, offset, n };

            for (auto& lvl : plan.levels)
            {
                const int count = (int) lvl.size();
                if (workers.empty() || count < 2 || (int) plan.scratch.size() < (int) workers.size() + 1)
                {
                    for (int si : lvl) runStep (a, si, 0);
                    continue;
                }
                // publish the level, then work on it too
                jobArgs = a;
                jobSteps = &lvl;
                jobTotal.store (count, std::memory_order_relaxed);
                jobDone.store (0, std::memory_order_relaxed);
                const uint64_t ticket = ++jobGen;
                jobNext.store (ticket << 32, std::memory_order_release);
                gen.store (ticket, std::memory_order_release);
                work (ticket, 0);
                while (jobDone.load (std::memory_order_acquire) < count) cpuRelax();
            }
        }

        static void runStep (const Args& a, int si, int thread)
        {
            Plan& plan = *a.plan;
            const float* const* in = a.in; const int numIn = a.numIn; float* const* out = a.out; const int numOut = a.numOut;
            const int offset = a.offset, n = a.n;
            const auto tmp = plan.buf (plan.scratch[(size_t) thread]);
            {
                auto& s = plan.steps[(size_t) si];

                if (si == plan.inputStep)
                {
                    for (size_t c = 0; c < s.outBuf.size(); ++c)
                    {
                        auto b = plan.buf (s.outBuf[c]);
                        if ((int) c < numIn && in[c] != nullptr)
                        {
                            std::memcpy (b.l, in[c] + offset, sizeof (float) * (size_t) n);
                            std::memcpy (b.r, in[c] + offset, sizeof (float) * (size_t) n);
                        }
                        else { std::memset (b.l, 0, sizeof (float) * (size_t) n); std::memset (b.r, 0, sizeof (float) * (size_t) n); }
                    }
                    return;
                }

                // gather the inputs
                for (size_t p = 0; p < s.in.size(); ++p)
                {
                    if (s.inSum[p] < 0) { s.in[p] = plan.buf (s.inDirect[p]); continue; }
                    auto sum = plan.buf (s.inSum[p]);
                    std::memset (sum.l, 0, sizeof (float) * (size_t) n);
                    std::memset (sum.r, 0, sizeof (float) * (size_t) n);
                    for (auto& f : s.feeds[p])
                    {
                        auto src = plan.buf (f.srcBuf);
                        if (f.delay >= 0)
                        {
                            std::memcpy (tmp.l, src.l, sizeof (float) * (size_t) n);
                            std::memcpy (tmp.r, src.r, sizeof (float) * (size_t) n);
                            plan.delays[(size_t) f.delay].process (tmp.l, tmp.r, n);
                            src = tmp;
                        }
                        for (int i = 0; i < n; ++i) { sum.l[i] += f.gain * src.l[i]; sum.r[i] += f.gain * src.r[i]; }
                    }
                    s.in[p] = sum;
                }

                if (si == plan.outputStep)
                {
                    for (size_t p = 0; p < s.in.size(); ++p)
                    {
                        const int cl = 2 * (int) p, cr = cl + 1;
                        if (cl < numOut && out[cl] != nullptr) std::memcpy (out[cl] + offset, s.in[p].l, sizeof (float) * (size_t) n);
                        if (cr < numOut && out[cr] != nullptr) std::memcpy (out[cr] + offset, s.in[p].r, sizeof (float) * (size_t) n);
                    }
                    return;
                }

                for (size_t p = 0; p < s.out.size(); ++p) s.out[p] = plan.buf (s.outBuf[p]);

                const bool bypass = s.proc->bypassed.load (std::memory_order_relaxed);
                if (bypass)
                {
                    for (size_t p = 0; p < s.out.size(); ++p)
                    {
                        if (p == 0 && ! s.in.empty())
                        {
                            std::memcpy (s.out[0].l, s.in[0].l, sizeof (float) * (size_t) n);
                            std::memcpy (s.out[0].r, s.in[0].r, sizeof (float) * (size_t) n);
                        }
                        else { std::memset (s.out[p].l, 0, sizeof (float) * (size_t) n); std::memset (s.out[p].r, 0, sizeof (float) * (size_t) n); }
                    }
                    if (s.bypassDelay >= 0) plan.delays[(size_t) s.bypassDelay].process (s.out[0].l, s.out[0].r, n);
                }
                else
                {
                    // keep the bypass delay filled, so switching bypass on plays the right samples at once
                    if (s.bypassDelay >= 0)
                    {
                        std::memcpy (tmp.l, s.in[0].l, sizeof (float) * (size_t) n);
                        std::memcpy (tmp.r, s.in[0].r, sizeof (float) * (size_t) n);
                        plan.delays[(size_t) s.bypassDelay].process (tmp.l, tmp.r, n);
                    }
                    s.proc->process (s.in.data(), s.out.data(), n);
                }
            }
        }
    };
}
