#include "boost_connection.hpp"
#include "echo_client.hpp"
#include "echo_server.hpp"

#include <future>
#include <memory>
#include <print>

int main() {
  auto clientConnection =
      std::make_unique<TcpConnection>("127.0.0.1", 25000, "127.0.0.1", 25001);
  auto serverConnection =
      std::make_unique<TcpConnection>("127.0.0.1", 25001, "127.0.0.1", 25000);
  size_t msgSize = 15;
  size_t iters = 10;
  size_t seed = 42;
  EchoClient client(std::move(clientConnection), iters, msgSize, seed);
  EchoServer server(std::move(serverConnection), iters, msgSize);

  std::future<bool> clientResult =
      std::async(std::launch::async, &EchoClient::run, &client);
  std::future<bool> serverResult =
      std::async(std::launch::async, &EchoServer::run, &server);

  if (clientResult.get() && serverResult.get()) {
    std::println("Success!");
  } else {
    std::println("Fail!");
    return 1;
  }
}
