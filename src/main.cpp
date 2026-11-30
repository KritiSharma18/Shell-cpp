#include <cstdlib>
#include <cerrno>
#include <climits>
#include <cstring>
#include <cstdio>
#include <fcntl.h>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

struct Token {
  std::string text;
  bool isOperator;  // |  <  >  >>  1>  1>>  2>  2>>
};

struct Redirect {
  int fd;  // 0 = stdin, 1 = stdout, 2 = stderr
  std::string file;
  int flags;
};

struct Command {
  std::vector<std::string> args;
  std::vector<Redirect> redirects;
};

const std::set<std::string> builtins = {"echo", "exit", "type", "pwd", "cd"};

// ---------- Lexer: handles quotes, backslashes and operators ----------

bool tokenize(const std::string& line, std::vector<Token>& tokens) {
  std::string word;
  bool inWord = false;
  bool quoted = false;  // so that "2">f is not read as a stderr redirect

  auto endWord = [&] {
    if (inWord) tokens.push_back({word, false});
    word.clear();
    inWord = quoted = false;
  };

  for (size_t i = 0; i < line.size(); i++) {
    char c = line[i];
    if (c == ' ' || c == '\t') {
      endWord();
    } else if (c == '\'') {
      size_t end = line.find('\'', i + 1);
      if (end == std::string::npos) return false;
      word += line.substr(i + 1, end - i - 1);
      inWord = quoted = true;
      i = end;
    } else if (c == '"') {
      inWord = quoted = true;
      for (i++; i < line.size() && line[i] != '"'; i++) {
        if (line[i] == '\\' && i + 1 < line.size() &&
            std::string("\"\\$`").find(line[i + 1]) != std::string::npos)
          i++;
        word += line[i];
      }
      if (i >= line.size()) return false;
    } else if (c == '\\') {
      if (i + 1 >= line.size()) return false;
      word += line[++i];
      inWord = quoted = true;
    } else if (c == '|' || c == '<' || c == '>') {
      std::string op(1, c);
      if (c == '>' && !quoted && (word == "1" || word == "2")) {
        op = word + op;
        word.clear();
        inWord = false;
      }
      endWord();
      if (c == '>' && i + 1 < line.size() && line[i + 1] == '>') {
        op += '>';
        i++;
      }
      tokens.push_back({op, true});
    } else {
      word += c;
      inWord = true;
    }
  }
  endWord();
  return true;
}

// ---------- Parser: tokens -> pipeline of commands ----------

bool parse(const std::vector<Token>& tokens, std::vector<Command>& pipeline) {
  Command current;
  for (size_t i = 0; i < tokens.size(); i++) {
    const Token& t = tokens[i];
    if (!t.isOperator) {
      current.args.push_back(t.text);
    } else if (t.text == "|") {
      if (current.args.empty()) return false;
      pipeline.push_back(current);
      current = Command{};
    } else {
      if (i + 1 >= tokens.size() || tokens[i + 1].isOperator) return false;
      Redirect r;
      r.file = tokens[++i].text;
      if (t.text == "<") {
        r.fd = STDIN_FILENO;
        r.flags = O_RDONLY;
      } else {
        r.fd = t.text[0] == '2' ? STDERR_FILENO : STDOUT_FILENO;
        bool append = t.text.find(">>") != std::string::npos;
        r.flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
      }
      current.redirects.push_back(r);
    }
  }
  if (current.args.empty()) return false;
  pipeline.push_back(current);
  return true;
}

// ---------- Helpers ----------

bool isExecutable(const std::string& path) {
  struct stat info;
  return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
         access(path.c_str(), X_OK) == 0;
}

std::string findExecutable(const std::string& cmd) {
  if (cmd.find('/') != std::string::npos) return isExecutable(cmd) ? cmd : "";
  const char* pathEnv = std::getenv("PATH");
  std::stringstream ss(pathEnv ? pathEnv : "");
  std::string dir;
  while (std::getline(ss, dir, ':')) {
    std::string full = (dir.empty() ? "." : dir) + "/" + cmd;
    if (isExecutable(full)) return full;
  }
  return "";
}

bool applyRedirects(const std::vector<Redirect>& redirects) {
  for (const auto& r : redirects) {
    int fd = open(r.file.c_str(), r.flags, 0644);
    if (fd < 0) {
      perror(r.file.c_str());
      return false;
    }
    dup2(fd, r.fd);
    close(fd);
  }
  return true;
}

// ---------- Builtins ----------

int runBuiltin(const std::vector<std::string>& args) {
  const std::string& cmd = args[0];
  if (cmd == "echo") {
    for (size_t i = 1; i < args.size(); i++)
      std::cout << (i > 1 ? " " : "") << args[i];
    std::cout << std::endl;
  } else if (cmd == "pwd") {
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof(cwd))) {
      perror("pwd");
      return 1;
    }
    std::cout << cwd << std::endl;
  } else if (cmd == "type") {
    if (args.size() < 2) return 0;
    const std::string& name = args[1];
    std::string path = findExecutable(name);
    if (builtins.count(name)) {
      std::cout << name << " is a shell builtin" << std::endl;
    } else if (!path.empty()) {
      std::cout << name << " is " << path << std::endl;
    } else {
      std::cerr << name << ": not found" << std::endl;
      return 1;
    }
  } else if (cmd == "cd") {
    std::string dir = args.size() > 1 ? args[1] : "~";
    const char* home = std::getenv("HOME");
    if (home && (dir == "~" || dir.rfind("~/", 0) == 0)) dir.replace(0, 1, home);
    if (chdir(dir.c_str()) != 0) {
      std::cerr << "cd: " << dir << ": " << strerror(errno) << std::endl;
      return 1;
    }
  }
  return 0;
}

// ---------- Execution ----------

// Runs inside a child process and never returns.
[[noreturn]] void execChild(const Command& command) {
  if (!applyRedirects(command.redirects)) _exit(1);
  const auto& args = command.args;
  if (args[0] == "exit") _exit(args.size() > 1 ? std::atoi(args[1].c_str()) : 0);
  if (builtins.count(args[0])) _exit(runBuiltin(args));

  std::string path = findExecutable(args[0]);
  if (path.empty()) {
    std::cerr << args[0] << ": command not found" << std::endl;
    _exit(127);
  }
  std::vector<char*> argv;
  for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  execv(path.c_str(), argv.data());
  perror("execv");
  _exit(126);
}

void runPipeline(const std::vector<Command>& pipeline) {
  std::vector<pid_t> pids;
  int previousRead = -1;

  for (size_t i = 0; i < pipeline.size(); i++) {
    int fds[2] = {-1, -1};
    bool last = i + 1 == pipeline.size();
    if (!last && pipe(fds) < 0) {
      perror("pipe");
      break;
    }
    pid_t pid = fork();
    if (pid == 0) {
      if (previousRead != -1) {
        dup2(previousRead, STDIN_FILENO);
        close(previousRead);
      }
      if (!last) {
        close(fds[0]);
        dup2(fds[1], STDOUT_FILENO);
        close(fds[1]);
      }
      execChild(pipeline[i]);
    }
    if (pid > 0) pids.push_back(pid);
    else perror("fork");

    // The parent closes its copies so that readers can see end-of-file.
    if (previousRead != -1) close(previousRead);
    if (!last) close(fds[1]);
    previousRead = fds[0];
  }

  if (previousRead != -1) close(previousRead);
  for (pid_t pid : pids) waitpid(pid, nullptr, 0);
}

// A single builtin runs in the shell itself, so that cd and exit take effect.
void runBuiltinInShell(const Command& command) {
  int saved[3] = {dup(0), dup(1), dup(2)};
  if (applyRedirects(command.redirects)) runBuiltin(command.args);
  for (int fd = 0; fd < 3; fd++) {
    dup2(saved[fd], fd);
    close(saved[fd]);
  }
}

int main() {
  std::cout << std::unitbuf;
  std::cerr << std::unitbuf;

  std::string line;
  while (std::cout << "$ " && std::getline(std::cin, line)) {
    std::vector<Token> tokens;
    std::vector<Command> pipeline;
    if (!tokenize(line, tokens)) {
      std::cerr << "syntax error: unterminated quote or escape" << std::endl;
      continue;
    }
    if (tokens.empty()) continue;
    if (!parse(tokens, pipeline)) {
      std::cerr << "syntax error" << std::endl;
      continue;
    }

    const auto& args = pipeline[0].args;
    if (pipeline.size() == 1 && args[0] == "exit")
      return args.size() > 1 ? std::atoi(args[1].c_str()) : 0;
    if (pipeline.size() == 1 && builtins.count(args[0]))
      runBuiltinInShell(pipeline[0]);
    else
      runPipeline(pipeline);
  }
}
