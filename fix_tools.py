import sys


def patch(path, pairs):
    s = open(path).read()
    for old, new in pairs:
        assert s.count(old) == 1, (path, old[:70])
        s = s.replace(old, new)
    open(path, 'w').write(s)
    print('patched', path)


patch('src/serve/serve_websocket.cpp', [
    ('''    bool allowed = false;
    std::string note;
    {
      std::unique_lock<std::mutex> lock(self->relay_approval_mtx_);
      const bool released = self->relay_approval_cv_.wait_for(
          lock, std::chrono::seconds(600),
          [&] { return self->relay_approval_answered_; });
      allowed = released && self->relay_approval_allowed_;
      note = self->relay_approval_note_;
    }
    if (!released) note = "Nobody answered this approval request in time, so the tool did not run.";''',
     '''    bool allowed = false;
    bool released = false;
    std::string note;
    {
      std::unique_lock<std::mutex> lock(self->relay_approval_mtx_);
      released = self->relay_approval_cv_.wait_for(
          lock, std::chrono::seconds(600),
          [&] { return self->relay_approval_answered_; });
      allowed = released && self->relay_approval_allowed_;
      note = self->relay_approval_note_;
    }
    if (!released) note = "Nobody answered this approval request in time, so the tool did not run.";'''),
    ('boost::json::error_code jec;', 'boost::system::error_code jec;'),
])

print('fixes done')
