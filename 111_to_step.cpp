// Tool: Convert a 111.txt-style curve file into a simple STEP file
//
// Usage example:
//   111_to_step.exe 111.txt output.step
//
// Notes:
// - This writes a very simple STEP file containing two 3D B-spline curves
//   (z = 0 for all points), corresponding to curve A and curve B in 111.txt.
// - The STEP syntax is intentionally minimal and may need adjustment depending
//   on the target CAD/geometry system.

#include <algorithm>
#include <charconv>
#include <cctype>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// === User-configurable absolute paths =======================================
//
// 如果你想用“写死在代码里的绝对路径”来做转换：
// 1. 把 USE_HARDCODED_PATHS 设为 true
// 2. 把下面两个字符串改成你自己的绝对路径
//
// 例如：
//   constexpr bool USE_HARDCODED_PATHS = true;
//   const std::string INPUT_111_PATH  = "D:/data/111.txt";
//   const std::string OUTPUT_STEP_PATH = "D:/data/two_curves.step";
//
// 如果保持 USE_HARDCODED_PATHS 为 false，则按命令行参数读取：
//   111_to_step.exe 111.txt output.step

constexpr bool USE_HARDCODED_PATHS = false;
const std::string INPUT_111_PATH   = "E:\\Desktop\\exp_example\\input_111.txt";   // TODO: 修改为你的 111.txt 绝对路径
const std::string OUTPUT_STEP_PATH = "E:\\Desktop\\exp_example\\111output.step";     // TODO: 修改为你想要的 STEP 输出绝对路径

struct Point2D
{
  double x{};
  double y{};
};

struct CurveData
{
  int degree{ 3 };
  std::vector<Point2D> points;
};

static inline void trim(std::string& s)
{
  auto not_space = [](unsigned char c) { return !std::isspace(c); };
  s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
  s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
}

static std::vector<std::string> split(const std::string& s)
{
  std::vector<std::string> tokens;
  std::string current;
  for (char c : s)
  {
    if (std::isspace(static_cast<unsigned char>(c)))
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

// Read 111.txt-style file into two CurveData objects.
static bool read111File(const std::string& filePath, CurveData& curveA, CurveData& curveB)
{
  std::ifstream in{ filePath };
  if (!in.is_open())
  {
    std::cerr << "Cannot open 111 file: " << filePath << '\n';
    return false;
  }

  enum class Section
  {
    None,
    A,
    B
  };

  Section section = Section::None;
  bool degreeReadA = false;
  bool degreeReadB = false;
  bool afterHeaderA = false;
  bool afterHeaderB = false;

  std::string line;
  while (std::getline(in, line))
  {
    trim(line);
    if (line.empty())
    {
      continue;
    }

    if (line == "A A")
    {
      section = Section::A;
      degreeReadA = false;
      afterHeaderA = false;
      continue;
    }

    if (line == "B B")
    {
      section = Section::B;
      degreeReadB = false;
      afterHeaderB = false;
      continue;
    }

    if (section == Section::A)
    {
      if (!degreeReadA)
      {
        // Expect "degree N"
        auto tokens = split(line);
        if (tokens.size() >= 2 && tokens[0] == "degree")
        {
          curveA.degree = std::stoi(tokens[1]);
          degreeReadA = true;
          continue;
        }
        else
        {
          std::cerr << "Unexpected line for degree of curve A: " << line << '\n';
          return false;
        }
      }

      if (!afterHeaderA)
      {
        // Expect "interpolation true/false", but we ignore the value
        auto tokens = split(line);
        if (tokens.size() >= 2 && tokens[0] == "interpolation")
        {
          afterHeaderA = true;
          continue;
        }
        else
        {
          std::cerr << "Unexpected interpolation line for curve A: " << line << '\n';
          return false;
        }
      }

      // Now read points "x y"
      auto tokens = split(line);
      if (tokens.size() >= 2)
      {
        auto px = parseDouble(tokens[0]);
        auto py = parseDouble(tokens[1]);
        if (px && py)
        {
          curveA.points.push_back(Point2D{ *px, *py });
        }
      }
      continue;
    }

    if (section == Section::B)
    {
      if (!degreeReadB)
      {
        auto tokens = split(line);
        if (tokens.size() >= 2 && tokens[0] == "degree")
        {
          curveB.degree = std::stoi(tokens[1]);
          degreeReadB = true;
          continue;
        }
        else
        {
          std::cerr << "Unexpected line for degree of curve B: " << line << '\n';
          return false;
        }
      }

      if (!afterHeaderB)
      {
        auto tokens = split(line);
        if (tokens.size() >= 2 && tokens[0] == "interpolation")
        {
          afterHeaderB = true;
          continue;
        }
        else
        {
          std::cerr << "Unexpected interpolation line for curve B: " << line << '\n';
          return false;
        }
      }

      auto tokens = split(line);
      if (tokens.size() >= 2)
      {
        auto px = parseDouble(tokens[0]);
        auto py = parseDouble(tokens[1]);
        if (px && py)
        {
          curveB.points.push_back(Point2D{ *px, *py });
        }
      }
      continue;
    }
  }

  if (curveA.points.empty() || curveB.points.empty())
  {
    std::cerr << "Curve A or B has no points in " << filePath << '\n';
    return false;
  }

  return true;
}

// Generate distinct open-uniform knot values and multiplicities
// for a B-spline curve suitable for B_SPLINE_CURVE_WITH_KNOTS.
static void makeKnots(int degree,
  int numControlPoints,
  std::vector<double>& distinctKnots,
  std::vector<int>& multiplicities)
{
  const int p = degree;
  const int n = numControlPoints - 1;
  if (n < p)
  {
    // Not enough control points; fall back to simple [0,1].
    distinctKnots = { 0.0, 1.0 };
    multiplicities = { p + 1, p + 1 };
    return;
  }

  const int numInternal = n - p;

  distinctKnots.clear();
  multiplicities.clear();

  distinctKnots.push_back(0.0);
  multiplicities.push_back(p + 1);

  for (int j = 1; j <= numInternal; ++j)
  {
    double t = static_cast<double>(j) / static_cast<double>(numInternal + 1);
    distinctKnots.push_back(t);
    multiplicities.push_back(1);
  }

  distinctKnots.push_back(1.0);
  multiplicities.push_back(p + 1);
}

// Write a very simple STEP file containing two B-spline curves (curve A and B).
static bool writeStepFile(const std::string& outPath,
  const CurveData& curveA,
  const CurveData& curveB)
{
  std::ofstream out{ outPath };
  if (!out.is_open())
  {
    std::cerr << "Cannot open output STEP file: " << outPath << '\n';
    return false;
  }

  out << "ISO-10303-21;\n";
  out << "HEADER;\n";
  out << "  FILE_DESCRIPTION(('111 to STEP export'),'2;1');\n";
  out << "  FILE_NAME('" << outPath << "','',(''),(''),'', '111_to_step','');\n";
  out << "  FILE_SCHEMA(('CONFIG_CONTROL_DESIGN'));\n";
  out << "ENDSEC;\n";
  out << "DATA;\n";

  int id = 1;

  auto writeCurve = [&](const CurveData& curve, const std::string& name) {
    std::vector<int> pointIds;
    pointIds.reserve(curve.points.size());

    for (const auto& p : curve.points)
    {
      out << "#" << id << " = CARTESIAN_POINT('',(" << p.x << "," << p.y << ",0.0));\n";
      pointIds.push_back(id);
      ++id;
    }

    std::vector<double> distinctKnots;
    std::vector<int> multiplicities;
    makeKnots(curve.degree,
      static_cast<int>(curve.points.size()),
      distinctKnots,
      multiplicities);

    // Write knot multiplicities
    out << "#" << id << " = B_SPLINE_CURVE_WITH_KNOTS('"
        << name << "',"
        << curve.degree << ",(";

    for (std::size_t i = 0; i < pointIds.size(); ++i)
    {
      out << "#" << pointIds[i];
      if (i + 1 < pointIds.size())
      {
        out << ",";
      }
    }
    out << "),.UNSPECIFIED.,.F.,.F.,(";

    for (std::size_t i = 0; i < multiplicities.size(); ++i)
    {
      out << multiplicities[i];
      if (i + 1 < multiplicities.size())
      {
        out << ",";
      }
    }
    out << "),(";

    for (std::size_t i = 0; i < distinctKnots.size(); ++i)
    {
      out << distinctKnots[i];
      if (i + 1 < distinctKnots.size())
      {
        out << ",";
      }
    }
    out << "),.UNSPECIFIED.);\n";

    ++id;
  };

  writeCurve(curveA, "CurveA");
  writeCurve(curveB, "CurveB");

  out << "ENDSEC;\n";
  out << "END-ISO-10303-21;\n";

  return true;
}

int main(int argc, char* argv[])
{
  std::string inPath;
  std::string outPath;

  if constexpr (USE_HARDCODED_PATHS)
  {
    // 使用代码里写死的绝对路径
    inPath = INPUT_111_PATH;
    outPath = OUTPUT_STEP_PATH;
  }
  else
  {
    if (argc != 3)
    {
      std::cerr
        << "Usage:\n"
        << "  " << argv[0] << " 111.txt output.step\n\n"
        << "The input must follow the same format as 111.txt in this project:\n"
        << "A A\\n"
        << "degree <degA>\\n"
        << "interpolation true|false\\n"
        << "xA1 yA1\\n"
        << "...\\n"
        << "B B\\n"
        << "degree <degB>\\n"
        << "interpolation true|false\\n"
        << "xB1 yB1\\n"
        << "...\\n";
      return 1;
    }

    inPath = argv[1];
    outPath = argv[2];
  }

  CurveData curveA;
  CurveData curveB;

  if (!read111File(inPath, curveA, curveB))
  {
    std::cerr << "Failed to read curves from " << inPath << '\n';
    return 1;
  }

  if (!writeStepFile(outPath, curveA, curveB))
  {
    return 1;
  }

  std::cout << "Successfully wrote STEP file: " << outPath << '\n';
  return 0;
}


