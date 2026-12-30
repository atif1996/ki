export module ki.testing.router;

import std;
import ki;
import ki.test;

export namespace ki::testing {

// Hit is what a named handler saw: its name and the route parameters it was given.
struct Hit {
    ki::Status status = ki::Status::ok;
    std::string name{};
    std::vector<std::string> keys{};
    std::vector<std::string> values{};
    std::string body{};
};

// named returns a handler that reports its name and the request's route parameters, so tests can tell
// which handler a request reached the way chi's tests compare handler identities.
ki::Handler named(std::string name);

Hit serve(const ki::Router& router, std::string method, std::string target);

}  // namespace ki::testing
