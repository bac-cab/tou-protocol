#include "boost_connection.hpp"
#include "echo_client.hpp"
#include "echo_server.hpp"

#include <future>
#include <memory>
#include <print>

int main() {
  auto clientAddress = Address{"127.0.0.1", 25001};
  auto serverAddress = Address{"127.0.0.1", 25000};
  auto clientConnection = Connection::make(clientAddress, serverAddress);
  auto serverConnection = Connection::make(serverAddress, clientAddress);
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
