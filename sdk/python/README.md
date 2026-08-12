# Agent Engine Python SDK

从仓库根目录构建：

```powershell
cmake -S . -B build -DAGENT_ENGINE_BUILD_PYTHON_SDK=ON `
  -Dpybind11_DIR="$(python -m pybind11 --cmakedir)" `
  -DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Debug
python -m pytest sdk/python/graphflow_agent_engine/tests
```
