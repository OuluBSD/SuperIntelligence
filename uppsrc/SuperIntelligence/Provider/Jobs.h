#ifndef _SuperIntelligence_Provider_Jobs_h_
#define _SuperIntelligence_Provider_Jobs_h_

// Background work for GUIs and tools: each job runs on its own thread with a shared cancel flag; `done` runs
// afterwards on the thread the poster chooses (a GUI sets PostCallback, so done runs on the GUI thread).
// Shutdown/Cancel set the flag and wait; the `done` of a job still running then never runs. Headless.

NAMESPACE_UPP

class BackgroundJobs : NoCopy {
public:
	typedef Function<void (Function<void ()>)> Poster;

	BackgroundJobs();
	~BackgroundJobs() { Shutdown(); }

	// Without a poster `done` runs on the worker thread.
	void SetPoster(Poster p) { poster_ = pick(p); }

	// work runs on a worker thread; done (optional) runs after it, unless the jobs were shut down meanwhile.
	void Run(Function<void (std::atomic<bool>& cancel)> work, Function<void ()> done = Function<void ()>());
	// Cancels running jobs and waits up to timeout_ms for them to finish. No new jobs run afterwards.
	void Shutdown(int timeout_ms = 10000);
	// Like Shutdown, but later Run calls work again (a closed window that can be reopened).
	void Cancel(int timeout_ms = 10000);
	int  GetActive() const { return *active_; }

private:
	Poster                              poster_;
	std::shared_ptr<std::atomic<bool>>  cancel_;
	std::shared_ptr<std::atomic<bool>>  alive_;
	std::shared_ptr<std::atomic<int>>   active_;
};

END_UPP_NAMESPACE

#endif
