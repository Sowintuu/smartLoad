import json

from smartload_ui.protocol import LineDecoder, encode


def test_encode_with_id():
    data = encode("hello", {"protocol": 1}, 5)
    assert data.endswith(b"\n")
    assert json.loads(data) == {"type": "hello", "id": 5,
                                "payload": {"protocol": 1}}


def test_encode_without_payload_or_id():
    assert json.loads(encode("get_state")) == {"type": "get_state",
                                               "payload": {}}


def test_decoder_handles_split_and_multiple_lines():
    decoder = LineDecoder()
    assert decoder.feed(b'{"type":"a","payload":{}}\n{"type":') == [
        {"type": "a", "payload": {}}]
    assert decoder.feed(b'"b"}\r\n\n') == [{"type": "b", "payload": {}}]
    assert decoder.bad_lines == 0


def test_decoder_drops_invalid_lines():
    decoder = LineDecoder()
    messages = decoder.feed(b'nonsense\n[1,2]\n{"no_type":1}\n'
                            b'{"type":"ok"}\n')
    assert messages == [{"type": "ok", "payload": {}}]
    assert decoder.bad_lines == 3


def test_decoder_drops_overlong_lines():
    decoder = LineDecoder(max_line=20)
    assert decoder.feed(b"x" * 25) == []
    assert decoder.feed(b"yyy\n" + b'{"type":"t"}\n') == [
        {"type": "t", "payload": {}}]
    assert decoder.bad_lines == 1


def test_decoder_reset():
    decoder = LineDecoder()
    decoder.feed(b'{"type":')
    decoder.reset()
    assert decoder.feed(b'{"type":"x"}\n') == [{"type": "x", "payload": {}}]
