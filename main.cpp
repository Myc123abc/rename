#include "tk/variant.hpp"
#include "tk/error_handling.hpp"
#include "tk/base.hpp"

#include <vector>
#include <unordered_map>
#include <cassert>
#include <expected>
#include <ranges>
#include <optional>
#include <filesystem>
#include <string>

using namespace tk;

auto to_utf8(std::wstring_view input) -> std::string
{
  if (input.empty()) return {};

  auto size = WideCharToMultiByte(CP_UTF8, 0,
    input.data(), static_cast<int>(input.size()),
    nullptr, 0, nullptr, nullptr);

  auto result = std::string(size, '\0');

  WideCharToMultiByte(CP_UTF8, 0,
    input.data(), static_cast<int>(input.size()),
    result.data(), size, nullptr, nullptr);

  return result;
}

auto to_utf16(std::string_view input) -> std::wstring
{
  if (input.empty()) return {};

  auto size = MultiByteToWideChar(CP_UTF8, 0,
    input.data(), static_cast<int>(input.size()),
    nullptr, 0);

  auto result = std::wstring(size, L'\0');

  MultiByteToWideChar(CP_UTF8, 0,
    input.data(), static_cast<int>(input.size()),
    result.data(), size);

  return result;
}

namespace CmdArgParseErr
{

struct unknow_arg    { char const* arg{}; };
struct duplicate_arg { char const* arg{}; };
struct unsupported {};
struct must_have_opt_missing { char const* arg{}; };
struct arg_cnt_mismatch { char const* arg{}; };

using Type = Variant<
  unknow_arg,
  duplicate_arg,
  unsupported,
  must_have_opt_missing,
  arg_cnt_mismatch
>;

}

using CmdArgParseErrType = CmdArgParseErr::Type;

template <typename T>
class CmdArg
{
public:
  CmdArg()                         = default;
  ~CmdArg()                        = default;
  CmdArg(CmdArg const&)            = delete;
  CmdArg(CmdArg&&)                 = delete;
  CmdArg& operator=(CmdArg const&) = delete;
  CmdArg& operator=(CmdArg&&)      = delete;

  [[nodiscard]]
  auto init(int argc, wchar_t** args) noexcept -> std::expected<void, CmdArgParseErrType>
  {
    // Split arguments by options
    for (auto i = 1; i < argc;)
    {
      // Find option
      if (args[i][0] != '-') return std::unexpected(CmdArgParseErr::unsupported{});
      auto& opt = _args.emplace_back(to_utf8(args[i])).args;
      // Get arguments
      for (++i; i < argc;)
      {
        if (args[i][0] != '-')
        {
          opt.emplace_back(to_utf8(args[i]));
          ++i;
        }
        else break;
      }
    }

    // Validate options
    for (auto& arg : _args)
    {
      if (!_opts.contains(arg.opt)) return std::unexpected(CmdArgParseErr::unknow_arg{ arg.opt.data() });
      arg.enum_value = _opts[arg.opt].enum_value;
    }
    for (auto [opt, condition] : _opts)
    {
      auto res = get(condition.enum_value);

      if (condition.must_have && !res)
        return std::unexpected(CmdArgParseErr::must_have_opt_missing{ opt.data() });

      if (!res) continue;

      if (!condition.can_duplicate && res->size() > 1)
        return std::unexpected(CmdArgParseErr::duplicate_arg{ opt.data() });
      if (condition.args_cnt != -1 &&
        std::ranges::any_of(res.value(), [=](auto const& args) { return args.size() != condition.args_cnt; }))
        return std::unexpected(CmdArgParseErr::arg_cnt_mismatch{ opt.data() });
    }

    return {};
  }

  /**
   * Add a parsing option.
   *
   * @param opt Name of the option.
   * @param enum_value Used for replacing option string.
   * @param must_have Whether this option is required.
   * @param args_cnt Argument count:
   *                  -1 means any number of arguments,
   *                  0 means this option cannot have arguments,
   *                  other values mean the option must have exactly this number of arguments.
   * @param can_duplicate Whether this option can be duplicated.
   */
  void add_opt(std::string_view opt, T enum_value, bool must_have, uint args_cnt, bool can_duplicate) noexcept
  {
    _opts.emplace(opt, OptCondition{ enum_value, must_have, args_cnt, can_duplicate });
  }

  auto get(T enum_value) const noexcept -> std::optional<std::vector<std::span<std::string const>>>
  {
    if (auto res = _args
      | std::views::filter([enum_value](auto const& arg) { return arg.enum_value == enum_value; })
      | std::views::transform([](auto const& arg) { return std::span<std::string const>{ arg.args }; })
      | std::ranges::to<std::vector>(); !res.empty())
      return res;
    return {};
  }

  auto begin() const { return _args.begin(); }
  auto end()   const { return _args.end();   }

private:
  struct OptCondition
  {
    T    enum_value{};
    bool must_have{};
    uint args_cnt{};
    bool can_duplicate{};
  };
  struct Argument
  {
    std::string              opt;
    std::vector<std::string> args;
    T                        enum_value;
  };
  std::vector<Argument>                              _args;
  std::unordered_map<std::string_view, OptCondition> _opts;
};

enum class Type
{
  path,
  remove,
  remove_next_word,
  goto_,
  remove_to,
};

using RenameCmdArg = CmdArg<Type>;

auto get_new_filename(RenameCmdArg const& cmd_args, std::string filename) noexcept -> std::string
{
  // First, remove all the specific words.
  if (auto res = cmd_args.get(Type::remove); res)
  {
    for (std::string_view remove : res.value()[0])
    {
      size_t pos;
      while ((pos = filename.find(remove)) != std::string::npos)
        filename.erase(pos, remove.size());
    }
  }

  // Then process other arguments by sequence.
  size_t pos{};
  for (auto const& [opt, args, type] : cmd_args)
  {
    switch (type)
    {
    case Type::path:
    case Type::remove:
      break;

    case Type::remove_next_word:
    {
      if (auto beg = filename.find_first_not_of(" \t", pos); beg != std::string::npos)
      {
        if (auto res = filename.find_first_of(" \t", beg); res != std::string::npos)
        {
          filename.erase(pos, res + 1 - pos);
          pos = std::min(pos, filename.size());
        }
      }
    }
    break;

    case Type::goto_:
    {
      if (auto res = filename.find(args[0], pos); res != std::string::npos)
        pos = res;
    }
    break;

    case Type::remove_to:
    {
      if (auto res = filename.find(args[0], pos); res != std::string::npos)
      {
        filename.erase(pos, res + 1 - pos);
        pos = std::min(pos, filename.size());
      }
    }
    break;
    }
  }
  return std::move(filename);
}

auto wmain(int argc, wchar_t** args) -> int
{
  auto cmd_args = RenameCmdArg{};
  
  cmd_args.add_opt("--path", Type::path, true, 1, false);
  cmd_args.add_opt("--remove", Type::remove, false, -1, false);
  cmd_args.add_opt("--remove-next-word", Type::remove_next_word, false, 0, true);
  cmd_args.add_opt("--goto", Type::goto_, false, 1, true);
  cmd_args.add_opt("--remove-to", Type::remove_to, false, 1, true);

  if (auto res = cmd_args.init(argc, args); !res)
    res.error().visit(
      [](CmdArgParseErr::unknow_arg err) { exit("Failed to parse arguments, unknow option {}", err.arg); },
      [](CmdArgParseErr::duplicate_arg err) { exit("Duplicated option in arguements : {}", err.arg); },
      [](CmdArgParseErr::unsupported) { exit("Unsupport non-option usage."); },
      [](CmdArgParseErr::must_have_opt_missing err) { exit("Must add option {}.", err.arg); },
      [](CmdArgParseErr::arg_cnt_mismatch err) { exit("The number of arguemnts of option {} is wrong.", err.arg); }
    );

  auto path = cmd_args.get(Type::path).value()[0][0];
  exit_if(!std::filesystem::is_directory(path), "{} is not a valid directory.", path);

  auto to_str   = [](std::u8string_view str) -> std::string   { return { reinterpret_cast<char    const*>(str.data()), str.size() }; };
  auto to_u8str = [](std::string_view str)   -> std::u8string { return { reinterpret_cast<char8_t const*>(str.data()), str.size() }; };

  for (auto const& entry : std::filesystem::directory_iterator(path))
  {
    if (!entry.is_regular_file()) continue;
    auto path     = entry.path();
    auto filename = get_new_filename(cmd_args, to_str(path.filename().stem().u8string()));
    if (!filename.empty()) std::filesystem::rename(path, path.parent_path() / (to_u8str(filename) + path.filename().extension().u8string()));
  }

  return 0;
}
