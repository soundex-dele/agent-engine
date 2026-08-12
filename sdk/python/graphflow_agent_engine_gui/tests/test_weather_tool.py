from types import SimpleNamespace

import agent_engine_gui as gui

from graphflow_agent_engine import ToolExecutionResult


def test_weather_tool_geocodes_city_and_returns_current_conditions(monkeypatch):
    urls = []
    responses = iter(
        [
            {
                "results": [
                    {
                        "name": "Shanghai",
                        "admin1": "Shanghai",
                        "country": "China",
                        "latitude": 31.22222,
                        "longitude": 121.45806,
                    }
                ]
            },
            {
                "timezone": "Asia/Shanghai",
                "current": {
                    "time": "2026-08-04T10:00",
                    "temperature_2m": 31.5,
                    "apparent_temperature": 36.0,
                    "relative_humidity_2m": 70,
                    "precipitation": 0.0,
                    "weather_code": 2,
                    "wind_speed_10m": 12.3,
                },
                "current_units": {
                    "temperature_2m": "°C",
                    "apparent_temperature": "°C",
                    "relative_humidity_2m": "%",
                    "precipitation": "mm",
                    "wind_speed_10m": "km/h",
                },
            },
        ]
    )

    def fake_get_json(url):
        urls.append(url)
        return next(responses)

    monkeypatch.setattr(gui, "_get_json", fake_get_json)
    context = SimpleNamespace(cancellation_requested=False)

    result = gui.query_weather({"city": "Shanghai"}, context)

    assert "geocoding-api.open-meteo.com" in urls[0]
    assert "api.open-meteo.com" in urls[1]
    assert result["location"]["country"] == "China"
    assert result["condition"] == "partly cloudy"
    assert result["temperature"] == {"value": 31.5, "unit": "°C"}


def test_weather_tool_rejects_empty_city():
    result = gui.query_weather(
        {"city": "  "}, SimpleNamespace(cancellation_requested=False)
    )

    assert isinstance(result, ToolExecutionResult)
    assert result.success is False
    assert "city" in result.error_message


def test_weather_tool_honors_pre_execution_cancellation():
    result = gui.query_weather(
        {"city": "Shanghai"}, SimpleNamespace(cancellation_requested=True)
    )

    assert isinstance(result, ToolExecutionResult)
    assert result.success is False
    assert "cancelled" in result.error_message
