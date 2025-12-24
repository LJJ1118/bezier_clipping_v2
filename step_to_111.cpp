// Tool: Convert two STEP-format B-spline curves into 111.txt-style input file
//
// Usage (example):
//   step_to_111.exe curveA.stp curveB.stp output.txt
//
// Notes:
// - This is a very lightweight STEP "parser" that only supports a narrow subset:
//   It looks for entities like:
//     #123 = B_SPLINE_CURVE_WITH_KNOTS ( 'name', degree, ( x1, x2, ... ), ... );
//   or:
//     #123 = B_SPLINE_CURVE ( 'name', degree, ( x1, x2, ... ), ... );
//   and a corresponding CARTESIAN_POINT list:
//     #10 = CARTESIAN_POINT ( '', ( x, y, z ) );
// - The actual STEP standard is far more complex. This tool is intended for
//   simple, pre-cleaned STEP files where one 2D curve's control points can be
//   mapped directly to the interpolation points used by this project.
// - You will likely need to adapt the regexes / extraction rules to match the
//   exact STEP flavor exported by your CAD system.

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

// === User-configurable absolute paths =======================================
//
// 如果你想用“写死在代码里的绝对路径”来做转换：
// 1. 把 USE_HARDCODED_PATHS 设为 true
// 2. 把下面三个字符串改成你自己的绝对路径
//
// 例如：
//   constexpr bool USE_HARDCODED_PATHS = true;
//   const std::string STEP_A_PATH = "D:/data/curveA.stp";
//   const std::string STEP_B_PATH = "D:/data/curveB.stp";
//   const std::string OUTPUT_111_PATH = "D:/data/111_from_step.txt";
//
// 如果保持 USE_HARDCODED_PATHS 为 false，则按命令行参数读取：
//   step_to_111.exe curveA.step curveB.step output.txt

constexpr bool USE_HARDCODED_PATHS = false;
const std::string STEP_A_PATH = "D:/path/to/curveA.stp";          // TODO: 修改为你的 STEP A 绝对路径
const std::string STEP_B_PATH = "D:/path/to/curveB.stp";          // TODO: 修改为你的 STEP B 绝对路径
const std::string OUTPUT_111_PATH = "D:/path/to/output_111.txt";  // TODO: 修改为你想要的 111 输出绝对路径

struct Point2D
{
  double x{};
  double y{};
};

// Trim leading/trailing spaces
static inline void trim(std::string& s)
{
  auto not_space = [](unsigned char c) { return !std::isspace(c); };
  s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
  s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
}

// Split by given delimiter
static std::vector<std::string> split(const std::string& s, char delim)
{
  std::vector<std::string> tokens;
  std::string current;
  for (char c : s)
  {
    if (c == delim)
    {
      if (!current.empty())
      {
        tokens.push_back(current);
        current.clear();
      }
    }
    else
    {
      current.push_back(c);
    }
  }
  if (!current.empty())
  {
    tokens.push_back(current);
  }
  return tokens;
}

// Parse a double from string (locale-independent)
static std::optional<double> parseDouble(std::string_view sv)
{
  double value{};
  auto* begin = sv.data();
  auto* end = sv.data() + sv.size();
  auto [ptr, ec] = std::from_chars(begin, end, value);
  if (ec != std::errc())
  {
    return std::nullopt;
  }
  return value;
}

// Very lightweight STEP reader to extract degree and 2D points.
// It assumes:
// - All relevant CARTESIAN_POINTs are 2D (x, y) or 3D (x, y, z) where z is ignored.
// - The order of points read from the file is already appropriate for the curve.
//
// For a robust production converter you would need a full STEP parser that
// understands the relationship between B_SPLINE_CURVE entities and their
// control points; here we keep things intentionally simple.
struct StepCurveData
{
  int degree{ 3 };
  std::vector<Point2D> points;
};

static std::optional<StepCurveData> parseStepFile(const std::string& filePath)
{
  std::ifstream in{ filePath };
  if (!in.is_open())
  {
    std::cerr << "Cannot open STEP file: " << filePath << '\n';
    return std::nullopt;
  }

  StepCurveData result;

  std::string line;
  std::string content;
  while (std::getline(in, line))
  {
    content += line;
    content.push_back('\n');
  }

  // 1) 先收集所有 CARTESIAN_POINT：#id -> (x,y)
  std::unordered_map<int, Point2D> idToPt;
  {
    std::regex cpRe(
      R"(#([0-9]+)\s*=\s*CARTESIAN_POINT\s*\([^()]*\(\s*([-+0-9Ee\.]+)\s*,\s*([-+0-9Ee\.]+)(?:\s*,\s*([-+0-9Ee\.]+))?\s*\)\s*\))",
      std::regex::icase);

    auto begin = std::sregex_iterator(content.begin(), content.end(), cpRe);
    auto endIt = std::sregex_iterator();
    for (auto it = begin; it != endIt; ++it)
    {
      const std::smatch& m = *it;
      if (m.size() >= 4)
      {
        int id = std::stoi(m[1].str());
        std::string sx = m[2].str();
        std::string sy = m[3].str();
        trim(sx);
        trim(sy);
        auto px = parseDouble(sx);
        auto py = parseDouble(sy);
        if (px && py)
        {
          idToPt[id] = Point2D{ *px, *py };
        }
      }
    }
  }

  // 2) 在 B_SPLINE_CURVE*_WITH_KNOTS 里找 degree 和控制点引用列表
  {
    std::regex bcurveRe(
      R"(B_SPLINE_CURVE[_A-Z0-9]*\s*\([^,]*,\s*([0-9]+)\s*,\s*\(([^)]*)\))",
      std::regex::icase);
    std::smatch m;
    if (std::regex_search(content, m, bcurveRe))
    {
      if (m.size() >= 3)
      {
        // degree
        result.degree = std::stoi(m[1].str());

        // control point id 列表，如 "#10,#11,#12"
        std::string list = m[2].str();
        auto tokens = split(list, ',');
        for (auto& tok : tokens)
        {
          trim(tok);
          if (tok.empty() || tok[0] != '#') continue;
          int id = std::stoi(tok.substr(1));
          auto it = idToPt.find(id);
          if (it != idToPt.end())
          {
            result.points.push_back(it->second);
          }
        }
      }
    }
    else
    {
      // 退化情况：找不到 B_SPLINE_CURVE，退回到“按出现顺序拿所有 CARTESIAN_POINT”
      std::cerr << "Warning: B_SPLINE_CURVE entity not found in " << filePath
        << ", falling back to all CARTESIAN_POINT order.\n";
      for (const auto& [id, pt] : idToPt)
      {
        result.points.push_back(pt);
      }
    }
  }

  if (result.points.empty())
  {
    std::cerr << "No usable control points found in " << filePath << '\n';
    return std::nullopt;
  }

  return result;
}

// Write one curve (A or B) in the project's 111.txt format.
static void writeCurve(std::ostream& os,
  char curveLabel,
  const StepCurveData& data)
{
  os << curveLabel << ' ' << curveLabel << '\n';
  os << "degree " << data.degree << '\n';
  // STEP 里的点是 B-spline 的控制点，这里在 111.txt 中按“控制点模式”写出
  os << "interpolation false\n";

  for (const auto& p : data.points)
  {
    os << p.x << ' ' << p.y << '\n';
  }
}

int main(int argc, char* argv[])
{
  std::string stepAPath;
  std::string stepBPath;
  std::string outPath;

  if constexpr (USE_HARDCODED_PATHS)
  {
    // 使用代码里写死的绝对路径
    stepAPath = STEP_A_PATH;
    stepBPath = STEP_B_PATH;
    outPath = OUTPUT_111_PATH;
  }
  else
  {
    if (argc != 4)
    {
      std::cerr
        << "Usage:\n"
        << "  " << argv[0] << " curveA.step curveB.step output.txt\n\n"
        << "The output file will be in the same format as 111.txt:\n"
        << "A A\\n"
        << "degree <degA>\\n"
        << "interpolation true\\n"
        << "<x y> (one per line)\\n"
        << "...\\n"
        << "B B\\n"
        << "degree <degB>\\n"
        << "interpolation true\\n"
        << "<x y> (one per line)\\n";
      return 1;
    }

    stepAPath = argv[1];
    stepBPath = argv[2];
    outPath = argv[3];
  }

  auto curveA = parseStepFile(stepAPath);
  if (!curveA)
  {
    std::cerr << "Failed to parse STEP file for curve A: " << stepAPath << '\n';
    return 1;
  }

  auto curveB = parseStepFile(stepBPath);
  if (!curveB)
  {
    std::cerr << "Failed to parse STEP file for curve B: " << stepBPath << '\n';
    return 1;
  }

  std::ofstream out{ outPath };
  if (!out.is_open())
  {
    std::cerr << "Cannot open output file: " << outPath << '\n';
    return 1;
  }

  writeCurve(out, 'A', *curveA);
  out << '\n';
  writeCurve(out, 'B', *curveB);

  std::cout << "Successfully wrote curves to " << outPath << '\n';
  return 0;
}


