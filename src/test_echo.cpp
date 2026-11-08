#include "echo_client.hpp"
#include "echo_server.hpp"
#include "tcp_connection.hpp"

#include <future>
#include <memory>
#include <print>

int main() {
  auto clientConnection = std::make_unique<TcpConnection>("127.0.0.1", 25000);
  auto serverConnection = std::make_unique<TcpConnection>("127.0.0.1", 25001);
  size_t msgSize = 15;
  size_t iters = 10;
  size_t seed = 42;
  EchoClient client(std::move(clientConnection), iters, msgSize, seed);
  EchoServer server(std::move(clientConnection), iters, msgSize);

  std::future<bool> clientResult =
      std::async(std::launch::async, &EchoClient::run, &client);
  std::future<bool> serverResult =
      std::async(std::launch::async, &EchoServer::run, &server);

  if (clientResult.get() && serverResult.get()) {
    std::println("Success!");
  } else {
    std::println("Fail!");
  }
}
