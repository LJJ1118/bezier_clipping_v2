// September 3, 2022
// by SM
// curve intersection

// April 10, 2024
// use import std;

// February 27, 2025
// SFML v2 -> v3; breaking changes

// March 1, 2025
// a vcpkg issue:
// - GImGui is nullptr after using SFML v3
// - workaround: add downloaded imgui v1.91.8 and imgui-SFML v3.0

// March 5, 2025
// issue; GImGui is nullptr.
// only one file, imgui-SFML.cpp, needs adding for workaround.

#include <imgui.h>
#include <imgui-SFML.h>
#include <SFML/Graphics.hpp>
#include <SFML/System/Clock.hpp>

#include <fstream>
#include <regex>

import Bspline;
import FileDialog;
import Grid;
import NodeInfo;
import Point;
import std;

// ============================================================================
// STEP 曲线解析（复用 step_to_111.cpp 的简化规则）
// ============================================================================

struct StepCurveDataForBezier
{
  int degree{ 3 };
  std::vector<Point> ctrl;
  std::vector<double> knots;
};

static std::optional<StepCurveDataForBezier> parseStepFileForBezier(const std::string& filePath)
{
  std::ifstream in{ filePath };
  if (!in.is_open())
  {
    std::println(stderr, "Cannot open STEP file: {}", filePath);
    return std::nullopt;
  }

  StepCurveDataForBezier result;

  std::string line;
  std::string content;
  while (std::getline(in, line))
  {
    content += line;
    content.push_back('\n');
  }

  // 1) 先收集所有 CARTESIAN_POINT：#id -> (x,y)
  std::unordered_map<int, Point> idToPt;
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
        const std::string sx = m[2].str();
        const std::string sy = m[3].str();
        try
        {
          double x = std::stod(sx);
          double y = std::stod(sy);
          idToPt[id] = Point{ x, y };
        }
        catch (...) { /* 忽略解析失败的点 */ }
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
        result.degree = std::stoi(m[1].str());

        std::string list = m[2].str();
        std::vector<std::string> tokens;
        std::string cur;
        for (char c : list)
        {
          if (c == ',')
          {
            if (!cur.empty()) { tokens.push_back(cur); cur.clear(); }
          }
          else
          {
            cur.push_back(c);
          }
        }
        if (!cur.empty()) tokens.push_back(cur);

        for (auto& tok : tokens)
        {
          tok.erase(tok.begin(),
            std::find_if(tok.begin(), tok.end(),
              [](unsigned char ch) { return !std::isspace(ch); }));
          tok.erase(
            std::find_if(tok.rbegin(), tok.rend(),
              [](unsigned char ch) { return !std::isspace(ch); }).base(),
            tok.end());

          if (tok.empty() || tok[0] != '#') continue;
          int id = std::stoi(tok.substr(1));
          auto it = idToPt.find(id);
          if (it != idToPt.end())
          {
        result.ctrl.push_back(it->second);
          }
        }
      }
    }
    else
    {
      std::println(stderr,
        "Warning: B_SPLINE_CURVE entity not found in {}, falling back to all CARTESIAN_POINT order.",
        filePath);
      for (const auto& [id, pt] : idToPt)
      {
        result.ctrl.push_back(pt);
      }
    }
  }

  // 3) 解析节点向量（根据 multiplicities + distinctKnots 展开）
  {
    std::regex knotsRe(
      R"(B_SPLINE_CURVE[_A-Z0-9]*\s*\([^,]*,\s*[0-9]+\s*,\s*\([^)]*\)\s*,[^,]*,[^,]*,[^,]*,\s*\(([^)]*)\)\s*,\s*\(([^)]*)\))",
      std::regex::icase);
    std::smatch m;
    if (std::regex_search(content, m, knotsRe))
    {
      if (m.size() >= 3)
      {
        std::string multStr = m[1].str();
        std::string knotStr = m[2].str();

        // 解析 multiplicities
        std::vector<int> mults;
        {
          std::vector<std::string> toks;
          std::string cur;
          for (char c : multStr)
          {
            if (c == ',')
            {
              if (!cur.empty()) { toks.push_back(cur); cur.clear(); }
            }
            else cur.push_back(c);
          }
          if (!cur.empty()) toks.push_back(cur);

          for (auto& t : toks)
          {
            t.erase(t.begin(),
              std::find_if(t.begin(), t.end(),
                [](unsigned char ch) { return !std::isspace(ch); }));
            t.erase(
              std::find_if(t.rbegin(), t.rend(),
                [](unsigned char ch) { return !std::isspace(ch); }).base(),
              t.end());
            if (!t.empty())
              mults.push_back(std::stoi(t));
          }
        }

        // 解析 distinct knots
        std::vector<double> distinct;
        {
          std::vector<std::string> toks;
          std::string cur;
          for (char c : knotStr)
          {
            if (c == ',')
            {
              if (!cur.empty()) { toks.push_back(cur); cur.clear(); }
            }
            else cur.push_back(c);
          }
          if (!cur.empty()) toks.push_back(cur);

          for (auto& t : toks)
          {
            t.erase(t.begin(),
              std::find_if(t.begin(), t.end(),
                [](unsigned char ch) { return !std::isspace(ch); }));
            t.erase(
              std::find_if(t.rbegin(), t.rend(),
                [](unsigned char ch) { return !std::isspace(ch); }).base(),
              t.end());
            if (!t.empty())
              distinct.push_back(std::stod(t));
          }
        }

        // 展开为完整节点向量
        if (mults.size() == distinct.size())
        {
          result.knots.clear();
          for (std::size_t i = 0; i < distinct.size(); ++i)
          {
            for (int k = 0; k < mults[i]; ++k)
            {
              result.knots.push_back(distinct[i]);
            }
          }
        }
      }
    }
  }

  if (result.ctrl.empty() || result.knots.empty())
  {
    std::println(stderr, "No usable control points/knots found in {}", filePath);
    return std::nullopt;
  }

  return result;
}

// 使用两个 STEP 文件，构造 Bspline 曲线并调用 Bezier-Clipping 求交。
// 该模式下不打开 GUI，只在终端打印交点与时间。
static int run_step_console_mode(const std::string& stepAPath,
  const std::string& stepBPath)
{
  std::println("Bezier-Clipping-NEW STEP console mode");
  std::println("Curve A STEP: {}", stepAPath);
  std::println("Curve B STEP: {}", stepBPath);

  auto dataA = parseStepFileForBezier(stepAPath);
  auto dataB = parseStepFileForBezier(stepBPath);

  if (!dataA || !dataB)
  {
    std::println(stderr, "Failed to parse STEP files.");
    return 1;
  }

  // 构造两条 B 样条曲线：直接使用控制点和节点向量（不再做插值重建）
  Bspline curve1{ dataA->degree };
  Bspline curve2{ dataB->degree };
  curve1.setID(0);
  curve2.setID(1);

  curve1.setFromCtrlKnots(dataA->degree, dataA->ctrl, dataA->knots);
  curve2.setFromCtrlKnots(dataB->degree, dataB->ctrl, dataB->knots);

  ParamInfo paramInfo{};
  paramInfo.decomposeFirst = false; // 与 GUI 缺省保持一致

  using namespace std::chrono;
  auto t0 = high_resolution_clock::now();

  findIntersection(curve1, curve2, paramInfo);

  auto t1 = high_resolution_clock::now();
  auto total_us = duration_cast<microseconds>(t1 - t0).count();

  std::println("\n[Bezier-Clipping-NEW] Total intersection time (including setup): {} microseconds",
    total_us);

  return 0;
}

// === 在这里配置默认的 STEP 曲线路径（仅供 GUI 按钮使用） ======================
//
// 修改下面两个常量为你自己的 STEP 曲线绝对路径或相对路径：
//  - kStepCurveAPath: 曲线 A
//  - kStepCurveBPath: 曲线 B
//
// 然后在程序界面中点击 “Find intersection from STEP (paths in main.cpp)” 按钮即可。
//
static constexpr const char* kStepCurveAPath =
  ".\\InterCurve\\inflexion_point_curve1.step";
static constexpr const char* kStepCurveBPath =
  ".\\InterCurve\\inflexion_point_curve3.step";

auto main(int argc, char* argv[]) -> int
{
  try
  {
    // 命令行模式：如果给了两个 STEP 路径，则直接在控制台模式下运行（不打开 GUI）
    if (argc == 3)
    {
      return run_step_console_mode(argv[1], argv[2]);
    }

    // GUI 模式（原有交互界面）
    //std::ios_base::sync_with_stdio(false);
    ParamInfo paramInfo{};
    int degreeA{ 3 };
    int degreeB{ 3 };
    Bspline curve1{ degreeA };
    Bspline curve2{ degreeB };
    curve1.setID(0);
    curve2.setID(1);
    sf::VertexArray va1{ sf::PrimitiveType::LineStrip }; // for curve1.drawCurve()
    sf::VertexArray va2{ sf::PrimitiveType::LineStrip }; // for curve2.drawCurve()

    sf::RenderWindow window{
      sf::VideoMode{{1000, 800}},
      "Curve Intersection",
      sf::Style::Titlebar | sf::Style::Close };

    window.setFramerateLimit(60);
    window.setPosition(sf::Vector2i{ 300, 50 });
    if (!ImGui::SFML::Init(window))
    {
      throw std::runtime_error{ "ImGui::SFML::Init error" };
    }

    sf::RenderWindow childWindow{
      sf::VideoMode{{290, 790}},
      "Operations",
      sf::Style::Titlebar };

    childWindow.setFramerateLimit(60);
    if (!ImGui::SFML::Init(childWindow))
    {
      throw std::runtime_error{ "ImGui::SFML::Init error" };
    }

    sf::Vector2i pos{ window.getPosition() };
    pos.x += window.getSize().x;

    childWindow.setPosition(pos);

    sf::Clock deltaClock;

    bool curve1EditMode{};
    bool curve2EditMode{};
    bool curve1ConvexHull{};
    bool curve2ConvexHull{};
    //bool curve1ControlPolygon{};
    //bool curve2ControlPolygon{};
    bool gridMode{ true };
    bool gridSnapMode{ true };
    bool imguiOpen{ true };

    /*ImFontAtlas my_ImFontAtlas{};
    ImGui::CreateContext(&my_ImFontAtlas);*/

    while (window.isOpen())
    {
      sf::Vector2u windowSize{ window.getSize() };

      while (const std::optional event{ window.pollEvent() })
      {
        ImGui::SFML::ProcessEvent(window, *event);

        if (event->is<sf::Event::Closed>())
        {
          if (childWindow.isOpen())
          {
            childWindow.close();
          }

          window.close();
          ImGui::SFML::Shutdown();
          return 0;
        }
        else if (const auto* mousePressed{ event->getIf<sf::Event::MouseButtonPressed>() })
        {
          if (mousePressed->button == sf::Mouse::Button::Left)
          {
            sf::Vector2i mPos{ sf::Mouse::getPosition(window) };
            if (gridSnapMode)
            {
              mPos.x = static_cast<int>(std::roundf(static_cast<float>(mPos.x) / 50.0f)) * 50;
              mPos.y = static_cast<int>(std::roundf(static_cast<float>(mPos.y) / 50.0f)) * 50;
            }
            std::println("{} {}", mPos.x, window.getSize().y - mPos.y);
            if (curve1EditMode)
            {
              if (curve1.interpolationMode)
              {
                curve1.addInterpolationPoint(
                  Point{ static_cast<double>(mPos.x), static_cast<double>(window.getSize().y - mPos.y) });
              }
              else
              {
                curve1.addPointAndKnots(
                  Point{ static_cast<double>(mPos.x), static_cast<double>(window.getSize().y - mPos.y) });
              }
            }
            if (curve2EditMode)
            {
              if (curve2.interpolationMode)
              {
                curve2.addInterpolationPoint(
                  Point{ static_cast<double>(mPos.x), static_cast<double>(window.getSize().y - mPos.y) });
              }
              else
              {
                curve2.addPointAndKnots(
                  Point{ static_cast<double>(mPos.x), static_cast<double>(window.getSize().y - mPos.y) });
              }
            }
          }
        }
      } // end of main window event polling

      // Child window event processing
      if (childWindow.isOpen())
      {
        while (const std::optional event{ childWindow.pollEvent() })
        {
          ImGui::SFML::ProcessEvent(childWindow, *event);
          if (event->is<sf::Event::Closed>())
          {
            childWindow.close();
            ImGui::SFML::Shutdown(childWindow);
          }
        }
      }

      // Update
      const sf::Time dt{ deltaClock.restart() };

      ImGui::SFML::Update(window, dt);

      if (childWindow.isOpen())
      {
        ImGui::SFML::Update(childWindow, dt);
      }

      // Add ImGui widgets in the child window
      if (childWindow.isOpen()) {
        ImGui::SFML::SetCurrentWindow(childWindow); // added 2025. 2.27
        ImGui::SetNextWindowPos(ImVec2{ 5.f, 5.f }); // , ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2{ 280.f, 780.f });

        ImGui::Begin(
          "Operations",
          &imguiOpen,
          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar);
        ImGui::BeginGroup();

        ImGui::Checkbox("Show grid", &gridMode);
        ImGui::Checkbox("Grid snap", &gridSnapMode);

        ImGui::Separator();
        ImGui::NewLine();

        // launch a file dialog for loading points
        if (ImGui::Button("Load points from the file"))
        {
          curve1EditMode = false;
          curve2EditMode = false;
          curve1ConvexHull = false;
          curve2ConvexHull = false;
          /*curve1ControlPolygon = false;
          curve2ControlPolygon = false;*/

          std::string filePathName;
          std::string fileName;
          if (launchFileDialog('o', filePathName, fileName))
          {
            loadPoints(curve1, curve2, filePathName);
            degreeA = curve1.getDegree();
            degreeB = curve2.getDegree();
            paramInfo.iPoints.clear();
          }
        }

        // launch a file dialog for saving points
        if (ImGui::Button("Save points to the file"))
        {
          curve1EditMode = false;
          curve2EditMode = false;
          std::string filePathName;
          std::string fileName;
          if (launchFileDialog('s', filePathName, fileName))
          {
            savePoints(curve1, curve2, filePathName);
          }
        }

        ImGui::Separator();
        ImGui::NewLine();

        if (ImGui::Button("Add a point to curve A"))
        {
          curve1EditMode = true;
          curve2EditMode = false;
          paramInfo.iPoints.clear();
        }
        if (ImGui::Button("Delete the last point from curve A"))
        {
          paramInfo.iPoints.clear();

          if (curve1.interpolationMode)
          {
            curve1.deleteLastInterpolationPoint();
          }
          else
          {
            curve1.deleteLastPointAndKnots();
          }
        }

        if (ImGui::Button("Erase curve A"))
        {
          curve1EditMode = false;
          curve2EditMode = false;
          curve1.clear();
          paramInfo.iPoints.clear();
        }

        //ImGui::Checkbox("Control Polygon for A", &curve1ControlPolygon);
        ImGui::Checkbox("Convex Hull for A", &curve1ConvexHull);

        if (ImGui::InputInt("degree A", &degreeA))
        {
          curve1EditMode = false;
          curve2EditMode = false;
          degreeA = std::clamp(degreeA, 1, 10);
          curve1.changeDegree(degreeA);
          paramInfo.iPoints.clear();
        }

        if (curve1.getInterpolationPointSize() != 0 || curve1.getControlPointSize() != 0) ImGui::BeginDisabled();
        ImGui::Checkbox("Interpolation Mode for A", &curve1.interpolationMode);
        if (curve1.getInterpolationPointSize() != 0 || curve1.getControlPointSize() != 0) ImGui::EndDisabled();

        ImGui::Separator();
        ImGui::NewLine();

        if (ImGui::Button("Add a point to curve B"))
        {
          curve1EditMode = false;
          curve2EditMode = true;
          paramInfo.iPoints.clear();
        }
        if (ImGui::Button("Delete the last point from curve B"))
        {
          paramInfo.iPoints.clear();

          if (curve2.interpolationMode)
          {
            curve2.deleteLastInterpolationPoint();
          }
          else
          {
            curve2.deleteLastPointAndKnots();
          }
        }

        if (ImGui::Button("Erase curve B"))
        {
          curve1EditMode = false;
          curve2EditMode = false;
          curve2.clear();
          paramInfo.iPoints.clear();
        }

        //ImGui::Checkbox("Control Polygon for B", &curve2ControlPolygon);
        ImGui::Checkbox("Convex Hull for B", &curve2ConvexHull);

        if (ImGui::InputInt("degree B", &degreeB))
        {
          curve1EditMode = false;
          curve2EditMode = false;
          degreeB = std::clamp(degreeB, 1, 10);
          curve2.changeDegree(degreeB);
          paramInfo.iPoints.clear();
        }

        if (curve2.getInterpolationPointSize() != 0 || curve2.getControlPointSize() != 0) ImGui::BeginDisabled();
        ImGui::Checkbox("Interpolation Mode for B", &curve2.interpolationMode);
        if (curve2.getInterpolationPointSize() != 0 || curve2.getControlPointSize() != 0) ImGui::EndDisabled();


        ImGui::Separator();
        ImGui::NewLine();

        ImGui::Checkbox("Decompose curves first", &paramInfo.decomposeFirst);


        ImGui::Checkbox("Save to `calc.log`\n(last execution only)", &Bspline::DEBUG);

        if (ImGui::Button("Find intersection"))
        {
          curve1EditMode = false;
          curve2EditMode = false;
          curve1ConvexHull = false;
          curve2ConvexHull = false;
          /*curve1ControlPolygon = false;
          curve2ControlPolygon = false;*/

          window.clear();
          if (gridMode)
          {
            drawGrids(window, windowSize.x, windowSize.y, 50);
          }
          curve1.drawCurve(window, sf::Color::Green, va1);
          curve2.drawCurve(window, sf::Color::Yellow, va2);
          window.display();

          paramInfo.iterationNum = 0;
          paramInfo.iPoints.clear();
          paramInfo.vNodeInfo.clear();

          if (Bspline::DEBUG)
          {
            Bspline::logFile.open("calc.log", std::ios::out);
            if (!Bspline::logFile.is_open())
            {
              std::println(stderr, "file open error");
              Bspline::DEBUG = false;
            }
          }

          findIntersection(curve1, curve2, paramInfo);

          if (Bspline::DEBUG)
          {
            Bspline::logFile.close();
          }
        }

        // -----------------------------------------------------------------
        // 使用 main.cpp 中配置好的 STEP 文件路径，直接运行求交并把结果和时间
        // 打印到终端（不依赖当前界面上的曲线）
        // -----------------------------------------------------------------
        if (ImGui::Button("Find intersection from STEP (paths in main.cpp)"))
        {
          // 这里不修改当前界面上的曲线，只是在后台跑一遍 STEP 求交
          int rc = run_step_console_mode(kStepCurveAPath, kStepCurveBPath);
          if (rc != 0)
          {
            std::println(stderr, "STEP intersection failed with code {}", rc);
          }
        }

        ImGui::Separator();
        ImGui::NewLine();

        static std::array<char, 512> text{ "Find intersection points\nbetween two B-spline curves\nusing Bezier clipping" };

        //static ImGuiInputTextFlags flags = ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_ReadOnly;
        //ImGui::CheckboxFlags("ImGuiInputTextFlags_ReadOnly", &flags, ImGuiInputTextFlags_ReadOnly);
        //ImGui::CheckboxFlags("ImGuiInputTextFlags_AllowTabInput", &flags, ImGuiInputTextFlags_AllowTabInput);
        //ImGui::CheckboxFlags("ImGuiInputTextFlags_CtrlEnterForNewLine", &flags, ImGuiInputTextFlags_CtrlEnterForNewLine);
        ImGui::InputTextMultiline(
          "##source",
          text.data(),
          text.size(),
          ImVec2{ -FLT_MIN, ImGui::GetTextLineHeight() * 16 },
          ImGuiInputTextFlags_ReadOnly);

        ImGui::EndGroup();
        ImGui::End();
      }

      window.clear();


      if (gridMode)
      {
        drawGrids(window, windowSize.x, windowSize.y, 50);
      }

      curve1.drawCurve(window, sf::Color::Green, va1);

      /*if (curve1ControlPolygon)
      {
          curve1.drawControlPolygon(window);
      }*/

      if (curve1ConvexHull)
      {
        curve1.drawConvexHull(window, sf::Color::Cyan);
      }

      curve2.drawCurve(window, sf::Color::Yellow, va2);

      /*if (curve2ControlPolygon)
      {
          curve2.drawControlPolygon(window);
      }*/
      if (curve2ConvexHull)
      {
        curve2.drawConvexHull(window, sf::Color::Magenta);
      }

      for (auto& p : paramInfo.iPoints)
      {
        sf::CircleShape c{ 3 };
        c.setPosition({ static_cast<float>(p.x) - c.getRadius(), windowSize.y - static_cast<float>(p.y) - c.getRadius() });
        window.draw(c);
      }

      ImGui::SFML::Render(window);

      window.display();

      // Child window drawing
      if (childWindow.isOpen())
      {
        childWindow.clear();
        ImGui::SFML::Render(childWindow);
        childWindow.display();
      }
    } // end of while(window.isOpen())

  }
  catch (const std::exception& e)
  {
    std::println(stderr, "{}", e.what());
    return 1;
  }
  catch (...)
  {
    std::println(stderr, "something wrong");
    return 1;
  }
}
