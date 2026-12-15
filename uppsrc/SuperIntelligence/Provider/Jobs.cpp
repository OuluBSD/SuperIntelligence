#include "Provider.h"

NAMESPACE_UPP

BackgroundJobs::BackgroundJobs()
{
	cancel_ = std::make_shared<std::atomic<bool>>(false);
	alive_ = std::make_shared<std::atomic<bool>>(true);
	active_ = std::make_shared<std::atomic<int>>(0);
}

void BackgroundJobs::Run(Function<void (std::atomic<bool>&)> work, Function<void ()> done)
{
	if(!*alive_)
		return;
	std::shared_ptr<std::atomic<bool>> cancel = cancel_;
	std::shared_ptr<std::atomic<bool>> alive = alive_;
	std::shared_ptr<std::atomic<int>> active = active_;
	(*active)++;
	// The poster is copied so the worker never touches this object.
	Poster post = poster_ ? Poster(poster_) : Poster();
	Thread::Start([=]() mutable {
		work(*cancel);
		if(done && *alive) {
			if(post)
				post([alive, done] { if(*alive) done(); });
			else
				done();
		}
		(*active)--;
	});
}

void BackgroundJobs::Shutdown(int timeout_ms)
{
	*alive_ = false;
	*cancel_ = true;
	int64 end = msecs() + timeout_ms;
	while(*active_ > 0 && msecs() < end)
		Sleep(10);
}

void BackgroundJobs::Cancel(int timeout_ms)
{
	Shutdown(timeout_ms);
	// Jobs still running hold the old flags; new jobs get fresh ones.
	cancel_ = std::make_shared<std::atomic<bool>>(false);
	alive_ = std::make_shared<std::atomic<bool>>(true);
}

END_UPP_NAMESPACE
