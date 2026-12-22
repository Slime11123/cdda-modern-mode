"""Run the native NPC dialogue regression against a local Chat Completions fixture."""

import argparse
import json
import os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from threading import Thread
from time import sleep


class DialogueFixture(BaseHTTPRequestHandler):
    def do_POST(self):
        try:
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            if body["model"] == "fixture-error":
                self.send_json(429, {"error": {"code": "rate_limit"}})
                return
            messages = body["messages"]
            if len(messages) == 1 and "max_tokens" in body:
                self.send_json(400, {"error": {"param": "max_tokens",
                                               "code": "unsupported_parameter"}})
                return
            content = self.response_content(body)
            reply = {"choices": [{"message": {"content": content}}]}
            if "This should be discarded." not in content:
                reply["usage"] = {"prompt_tokens": 31, "completion_tokens": 9}
                if len(messages) == 1:
                    reply["usage"]["total_tokens"] = 40
            self.send_json(200, reply)
        except (AssertionError, KeyError, ValueError) as error:
            self.send_error(400, str(error))

    def send_json(self, status, payload):
        body = json.dumps(payload).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def response_content(self, body):
        assert self.path == "/v1/chat/completions"
        assert self.headers["Authorization"] == "Bearer npc-dialogue-test"
        assert body["model"] == "fixture"
        messages = body["messages"]
        if len(messages) == 1:
            assert messages[0]["content"] == "Reply with only OK."
            assert body["max_completion_tokens"] == 16
            return "OK"
        assert messages[0]["role"] == "system"
        assert messages[0]["content"].startswith("NPC AI integration fixture.")
        assert messages[1]["role"] == "user"
        scene = json.loads(messages[1]["content"])
        if "npcs" in scene:
            if len(scene["npcs"]) == 1:
                assert "one short remark aloud" in messages[0]["content"]
                return json.dumps({"lines": [{"speaker": 1, "text": "It's quiet here."}]})
            assert len(scene["npcs"]) == 5, "NPC participant cap changed"
            assert all("weather" not in npc for npc in scene["npcs"]), "weather opted out"
            sleep(0.4)
            return json.dumps({"lines": [
                {"speaker": 12, "text": "Not a participant."},
                {"speaker": 1, "text": "今天晚上比昨天冷多了，我刚在门口站了一会儿，手都冻僵了。等会儿我们再把窗户检查一遍。"},
                {"speaker": 2, "text": "I'll find another blanket."},
            ]})
        assert "temperature_celsius" in scene["npc"]
        assert "weather" not in scene["npc"], "weather opted out"
        utterance = scene["player_utterance"]
        if utterance == "Host test":
            return json.dumps({"intent": "chat", "text": "Hello host."})
        if utterance == "Guest test":
            return json.dumps({"intent": "chat", "text": "Hello partner."})
        if utterance == "Could I have some water?":
            assert scene["can_remember"] is True
            assert "own_long_term_memories" not in scene
            observation = scene["npc"]["observed_player_equipment"]
            assert isinstance(scene["npc"]["visible_nearby_creatures"], list)
            assert len(observation["worn"]) == 1
            assert not (set(observation) - {"worn", "wielded"})
            assert len(scene["gift_candidates"]) == 1
            assert "water" in scene["gift_candidates"][0]["item"].lower()
            return json.dumps({"intent": "lie", "action": "gift", "gift": 1,
                               "text": "Here's the water.", "refusal": "No water for you."})
        if utterance == "Old request":
            assert scene["can_remember"] is True
            assert len(scene["own_long_term_memories"]) == 1
            assert "NPC gave the player a requested supply." in scene["own_long_term_memories"][0]
            sleep(0.6)
            return json.dumps({"intent": "provoke", "text": "This should be discarded."})
        if utterance == "May I have another drink?":
            assert scene["can_remember"] is False
            assert "own_long_term_memories" not in scene
            assert "observed_player_equipment" not in scene["npc"]
            assert "visible_nearby_creatures" not in scene["npc"]
            assert "worn" in scene["npc"], "NPC's own equipment setting should remain on"
            assert "supplies" not in scene["npc"]
            assert "gift_candidates" not in scene
            return json.dumps({"intent": "persuade", "action": "gift", "supply": "water",
                               "text": "Here, take this bottle.", "refusal": "I can't spare any."})
        assert utterance == "You're a coward."
        return json.dumps({"intent": "provoke", "text": "Say that again."})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("test_exe", type=Path)
    args = parser.parse_args()
    source = Path(__file__).resolve().parents[2]
    with ThreadingHTTPServer(("127.0.0.1", 0), DialogueFixture) as server:
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            env = dict(os.environ, CDDA_FP3D="1",
                       CDDA_NPC_DIALOGUE_TEST_URL=f"http://127.0.0.1:{server.server_port}/v1")
            # Run each world in a fresh process. The classic fixture deliberately
            # makes an NPC hostile and checks process-wide API request totals.
            for suite in ("fp3d_npc_dialogue_loopback,fp3d_npc_dialogue_input",
                          "fp3d_realtime_npc_dialogue_loopback"):
                with TemporaryDirectory(prefix="cdda-npc-dialogue-", dir=source) as test_user:
                    user_dir = Path(test_user)
                    for subdir in ("config", "save", "templates"):
                        (user_dir / subdir).mkdir()
                    report = user_dir / "result.txt"
                    result = subprocess.run(
                        [str(args.test_exe.resolve()), f"--user-dir={user_dir.name}/", "--rng-seed=20261207",
                         "--out", str(report),
                         suite],
                        cwd=source, env=env, timeout=100, check=False,
                        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                    )
                    if report.exists():
                        print(report.read_text(encoding="utf-8", errors="replace"))
                    if result.returncode:
                        return result.returncode
            return 0
        finally:
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    raise SystemExit(main())
