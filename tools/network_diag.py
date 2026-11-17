"""RME application-overlay diagnostics. Standard library only; not an IP router."""
from __future__ import annotations

import argparse
import hashlib
import heapq
import hmac
import html
import ipaddress
import json
import math
import os
import secrets
import select
import socket
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

VERSION = 1
MAX_PACKET = 32768
MAX_NODES = 32


def require(condition, message):
    if not condition:
        raise ValueError(message)


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False).encode()


def make_topology(count=4, layout="ring", columns=3, base_port=29770, address="127.0.0.1"):
    require(type(count) is int and 2 <= count <= MAX_NODES, "need 2..32 nodes")
    require(type(base_port) is int and 1 <= base_port <= 65536 - count, "invalid port range")
    require(layout in ("ring", "grid", "torus"), "unknown layout")
    if layout != "ring":
        require(type(columns) is int and 2 <= columns <= count, "invalid column count")
    if layout == "torus":
        require(count % columns == 0 and columns >= 3 and count // columns >= 3,
                "torus needs a rectangular grid, at least 3 rows and 3 columns")
    edges = set()
    def link(a, b):
        if a != b:
            edges.add((f"N{a}", f"N{b}"))
            edges.add((f"N{b}", f"N{a}"))
    for i in range(count):
        if layout == "ring":
            link(i, (i + 1) % count)
        else:
            if i % columns + 1 < columns and i + 1 < count:
                link(i, i + 1)
            if i + columns < count:
                link(i, i + columns)
            if layout == "torus":
                link(i, (i // columns) * columns + (i + 1) % columns)
                link(i, (i + columns) % count)
    data = dict(nodes={f"N{i}": [address, base_port + i] for i in range(count)},
                edges=[list(e) for e in sorted(edges)], layout=layout, columns=columns)
    Topology(data)  # Validate generated addresses and graph using the same parser.
    return data


class Topology:
    def __init__(self, data):
        require(isinstance(data, dict), "topology must be an object")
        nodes = data.get("nodes", {})
        require(isinstance(nodes, dict) and 2 <= len(nodes) <= MAX_NODES, "need 2..32 nodes")
        self.nodes = {}
        for name, address in nodes.items():
            require(isinstance(name, str) and name.isascii() and name.replace("_", "").isalnum()
                    and 1 <= len(name) <= 24, "invalid node ID")
            require(isinstance(address, list) and len(address) == 2, "address must be [IPv4, port]")
            require(isinstance(address[0], str), "IPv4 address must be a string")
            ip = ipaddress.IPv4Address(address[0])
            require(not ip.is_unspecified and not ip.is_multicast, "use a specific unicast address")
            require(type(address[1]) is int and 1 <= address[1] <= 65535, "invalid UDP port")
            self.nodes[name] = (str(ip), address[1])
        require(len(set(self.nodes.values())) == len(self.nodes), "duplicate endpoints")
        edges = data.get("edges", [])
        require(isinstance(edges, list), "edges must be a list")
        self.edges = set()
        for edge in edges:
            require(isinstance(edge, list) and len(edge) == 2, "edge must be [source, destination]")
            a, b = edge
            require(isinstance(a, str) and isinstance(b, str)
                    and a in nodes and b in nodes and a != b, "invalid directed edge")
            require((a, b) not in self.edges, "duplicate directed edge")
            self.edges.add((a, b))
        self.fingerprint = hashlib.sha256(canonical({"nodes": self.nodes,
                                                    "edges": sorted(self.edges)})).hexdigest()

    @classmethod
    def load(cls, path):
        return cls(json.loads(Path(path).read_text(encoding="utf-8")))

    def path(self, path):
        require(isinstance(path, list) and 2 <= len(path) <= len(self.nodes), "path length invalid")
        require(all(isinstance(n, str) and n in self.nodes for n in path), "unknown node")
        require(len(set(path)) == len(path), "routing loop: repeated node")
        require(all((a, b) in self.edges for a, b in zip(path, path[1:])), "path uses absent edge")
        return path


def packet(data, topo, token):
    body = dict(data, version=VERSION, topology=topo.fingerprint)
    raw = canonical(body)
    raw = canonical({"body": body, "mac": hmac.new(token, raw, hashlib.sha256).hexdigest()})
    require(len(raw) <= MAX_PACKET, "packet too large")
    return raw


def unpack(raw, topo, token):
    require(len(raw) <= MAX_PACKET, "packet too large")
    outer = json.loads(raw)
    body = outer["body"]
    require(isinstance(body, dict) and body.get("version") == VERSION
            and body.get("topology") == topo.fingerprint, "protocol/topology mismatch")
    require(hmac.compare_digest(outer["mac"], hmac.new(token, canonical(body), hashlib.sha256).hexdigest()),
            "invalid authentication")
    require(isinstance(body.get("nonce"), str) and len(body["nonce"]) == 32, "invalid nonce")
    require(isinstance(body.get("type"), str), "invalid type")
    return body


def metrics(samples):
    valid = [s for s in samples if s is not None]
    loss = 1 - len(valid) / len(samples) if samples else 1
    ordered = sorted(valid)
    return {"sent": len(samples), "received": len(valid), "loss": loss,
            "median_ms": statistics.median(valid) if valid else None,
            "p95_ms": ordered[math.ceil(.95 * len(ordered)) - 1] if valid else None,
            "jitter_ms": statistics.mean(abs(a - b) for a, b in zip(valid, valid[1:]))
            if len(valid) > 1 else 0.0}


def edge_cost(m):
    """Heuristic application-path score, in ms-equivalents; NOT one-way delay."""
    loss, delay, jitter = m["loss"], m["median_ms"], m["jitter_ms"]
    require(isinstance(loss, (int, float)) and math.isfinite(loss) and 0 <= loss <= 1,
            "invalid loss")
    if delay is None or loss == 1:
        return math.inf
    require(all(isinstance(x, (int, float)) and math.isfinite(x) and x >= 0
                for x in (delay, jitter)), "invalid delay/jitter")
    return max(.001, delay + 2 * jitter + 250 * loss)


def shortest_path(nodes, costs, source, target, blocked=()):
    require(source in nodes and target in nodes, "unknown endpoint")
    queue, best = [(0., (source,))], {source: 0.}
    blocked = set(blocked)
    while queue:
        cost, path = heapq.heappop(queue)
        a = path[-1]
        if cost > best.get(a, math.inf):
            continue
        if a == target:
            return {"path": list(path), "score_ms": cost}
        for (u, v), weight in sorted(costs.items()):
            require(weight >= 0 and not math.isnan(weight), "Dijkstra needs nonnegative costs")
            if u != a or v in path or (u, v) in blocked or not math.isfinite(weight):
                continue
            next_cost = cost + weight
            if next_cost < best.get(v, math.inf):
                best[v] = next_cost
                heapq.heappush(queue, (next_cost, path + (v,)))
    return None


def topology_stats(nodes, edges):
    """Weak projection invariants plus directed strong components (not interchangeable)."""
    nodes = sorted(nodes)
    adjacency = {n: set() for n in nodes}
    directed = {n: set() for n in nodes}
    undirected = {tuple(sorted(e)) for e in edges}
    for a, b in edges:
        adjacency[a].add(b)
        adjacency[b].add(a)
        directed[a].add(b)

    def components(removed=None, missing=None):
        remaining = set(nodes) - {removed}
        result = []
        while remaining:
            reached, stack = set(), [min(remaining)]
            while stack:
                a = stack.pop()
                if a in reached or a == removed:
                    continue
                reached.add(a)
                stack += [b for b in adjacency[a] if b != removed and tuple(sorted((a, b))) != missing]
            remaining -= reached
            result.append(sorted(reached))
        return result

    weak = components()
    articulation = [n for n in nodes if len(components(removed=n)) > len(weak)]
    bridges = [list(e) for e in sorted(undirected) if len(components(missing=e)) > len(weak)]
    reach = {}
    for n in nodes:
        seen, stack = set(), [n]
        while stack:
            a = stack.pop()
            if a in seen:
                continue
            seen.add(a)
            stack += list(directed[a] - seen)
        reach[n] = seen
    remaining, strong = set(nodes), []
    while remaining:
        n = min(remaining)
        group = {b for b in remaining if b in reach[n] and n in reach[b]}
        remaining -= group
        strong.append(sorted(group))
    return {"weak_components": weak, "strong_components": strong,
            "weak_cycle_rank": len(undirected) - len(nodes) + len(weak),
            "weak_bridges": bridges, "weak_articulation_nodes": articulation}


def analyze(topo, reports, source, target):
    rows, costs = [], {}
    for a, b in sorted(topo.edges):
        m = reports.get(a, {}).get("links", {}).get(b, metrics([]))
        cost = edge_cost(m)
        costs[a, b] = cost
        rows.append(dict(source=a, target=b, **m, score_ms=cost if math.isfinite(cost) else None))
    live = [edge for edge, c in costs.items() if math.isfinite(c)]
    best = shortest_path(topo.nodes, costs, source, target)
    # Exclude every forward primary edge: an EDGE-disjoint alternate, not node-disjoint.
    alternate = shortest_path(topo.nodes, costs, source, target,
                              zip(best["path"], best["path"][1:])) if best else None
    return {"schema": VERSION, "topology": topo.fingerprint, "source": source, "target": target,
            "generated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
            "missing_nodes": sorted(set(topo.nodes) - set(reports)), "links": rows,
            "configured": topology_stats(topo.nodes, topo.edges),
            "observed": topology_stats(topo.nodes, live), "primary": best, "alternate": alternate,
            "score_definition": "median RTT + 2 * mean successive RTT delta + 250 * probe failure fraction"}


class Node:
    """Single-threaded nonblocking probe agent; no arbitrary-address relay."""
    def __init__(self, topo, name, token=b"", delay_ms=0, drop_every=0):
        require(name in topo.nodes, "unknown local node")
        require(0 <= delay_ms <= 2000 and 0 <= drop_every <= 1000, "invalid fault injection")
        require(ipaddress.ip_address(topo.nodes[name][0]).is_loopback or len(token) >= 16,
                "LAN agents require RME_NET_DIAG_TOKEN of at least 16 bytes")
        self.topo, self.name, self.token = topo, name, token
        self.delay, self.drop_every, self.counter = delay_ms / 1000, drop_every, 0
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            self.sock.bind(topo.nodes[name])
            self.sock.setblocking(False)
        except Exception:
            self.sock.close()
            raise
        self.pending, self.scans, self.routes, self.scheduled = {}, {}, {}, []
        self.sequence = 0
        self.next_control = 0.

    def close(self):
        self.sock.close()

    def send(self, message, address, fault=False):
        raw = packet(message, self.topo, self.token)
        if fault:
            self.counter += 1
            if self.drop_every and self.counter % self.drop_every == 0:
                return
            if self.delay:
                self.sequence += 1
                heapq.heappush(self.scheduled, (time.monotonic() + self.delay, self.sequence, raw, address))
                return
        self.sock.sendto(raw, address)

    def handle(self, body, address):
        kind, nonce = body["type"], body["nonce"]
        now = time.monotonic()
        if kind == "ping":
            source = body.get("source")
            require(source in self.topo.nodes and self.topo.nodes[source] == address
                    and (source, self.name) in self.topo.edges, "unconfigured ping source")
            self.send(dict(type="pong", nonce=nonce, source=self.name), address)
        elif kind == "pong":
            p = self.pending.get(nonce)
            if p and self.topo.nodes[p[1]] == address and body.get("source") == p[1]:
                scan, target, start, deadline = self.pending.pop(nonce)
                self.scans[scan]["values"][target].append((now - start) * 1000 if now <= deadline else None)
        elif kind == "scan":
            require(now >= self.next_control and not self.scans, "scan busy/rate limited")
            count, timeout = body.get("count"), body.get("timeout")
            require(type(count) is int and 1 <= count <= 32 and type(timeout) in (float, int)
                    and math.isfinite(timeout) and .02 <= timeout <= 3, "invalid scan budget")
            self.next_control = now + .2
            neighbors = sorted(b for a, b in self.topo.edges if a == self.name)
            self.scans[nonce] = dict(address=address, values={b: [] for b in neighbors},
                                     count=count, timeout=timeout, issued=0)
        elif kind == "route":
            require(len(self.routes) < 4 and now >= self.next_control, "route busy/rate limited")
            path = self.topo.path(body.get("path"))
            require(path[0] == self.name, "wrong origin")
            self.next_control = now + .02
            self.routes[nonce] = dict(address=address, start=now, deadline=now + 4, path=path)
            self.send(dict(type="hop", nonce=nonce, path=path, index=1, direction=1),
                      self.topo.nodes[path[1]], fault=True)
        elif kind == "hop":
            path = self.topo.path(body.get("path"))
            i, direction = body.get("index"), body.get("direction")
            require(type(i) is int and type(direction) is int and direction in (-1, 1)
                    and 0 <= i < len(path) and path[i] == self.name, "invalid hop/TTL")
            previous = i - direction
            require(0 <= previous < len(path) and self.topo.nodes[path[previous]] == address,
                    "unexpected hop source")
            if direction == -1 and i == 0:
                pending = self.routes.get(nonce)
                if pending and pending["path"] == path:
                    self.routes.pop(nonce)
                    self.send(dict(type="route_report", nonce=nonce, path=path,
                                   rtt_ms=(now - pending["start"]) * 1000), pending["address"])
            else:
                direction = -1 if i == len(path) - 1 else direction
                next_index = i + direction
                self.send(dict(type="hop", nonce=nonce, path=path, index=next_index, direction=direction),
                          self.topo.nodes[path[next_index]], fault=True)

    def step(self, wait=.005):
        readable, _, _ = select.select([self.sock], [], [], wait)
        if readable:
            for _ in range(128):
                try:
                    raw, address = self.sock.recvfrom(MAX_PACKET + 1)
                except (BlockingIOError, ConnectionResetError):
                    break
                try:
                    if not self.token:
                        require(ipaddress.ip_address(address[0]).is_loopback, "unauthenticated remote")
                    self.handle(unpack(raw, self.topo, self.token), address)
                except (ValueError, TypeError, KeyError, OverflowError, RecursionError, OSError):
                    pass
        now = time.monotonic()
        while self.scheduled and self.scheduled[0][0] <= now:
            _, _, raw, address = heapq.heappop(self.scheduled)
            self.sock.sendto(raw, address)
        for nonce, (scan, target, _, deadline) in list(self.pending.items()):
            if deadline <= now:
                self.pending.pop(nonce)
                self.scans[scan]["values"][target].append(None)
        for nonce, state in list(self.scans.items()):
            # One outstanding probe per edge; successive samples stay in send order.
            if state["issued"] < state["count"] and not any(p[0] == nonce for p in self.pending.values()):
                state["issued"] += 1
                for target in state["values"]:
                    probe = secrets.token_hex(16)
                    self.pending[probe] = (nonce, target, now, now + state["timeout"])
                    self.send(dict(type="ping", nonce=probe, source=self.name), self.topo.nodes[target], fault=True)
            elif state["issued"] == state["count"] and not any(p[0] == nonce for p in self.pending.values()):
                self.send(dict(type="scan_report", nonce=nonce, source=self.name,
                               links={b: metrics(s) for b, s in state["values"].items()}), state["address"])
                del self.scans[nonce]
        for nonce, state in list(self.routes.items()):
            if state["deadline"] <= now:
                self.send(dict(type="route_report", nonce=nonce, path=state["path"], rtt_ms=None), state["address"])
                del self.routes[nonce]


def collect(topo, token=b"", count=8, timeout=.2):
    require(type(count) is int and 1 <= count <= 32 and .02 <= timeout <= 3, "invalid probe budget")
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("0.0.0.0", 0))
        sock.setblocking(False)
        pending, reports = {}, {}
        for name, address in topo.nodes.items():
            nonce = secrets.token_hex(16)
            pending[nonce] = name
            sock.sendto(packet(dict(type="scan", nonce=nonce, count=count, timeout=timeout), topo, token), address)
        deadline = time.monotonic() + count * (timeout + .03) + 1
        while pending and time.monotonic() < deadline:
            if not select.select([sock], [], [], .02)[0]:
                continue
            try:
                raw, address = sock.recvfrom(MAX_PACKET + 1)
                body = unpack(raw, topo, token)
                name = pending.get(body["nonce"])
                if name and body["type"] == "scan_report" and body.get("source") == name and address == topo.nodes[name]:
                    require(isinstance(body.get("links"), dict), "invalid report")
                    for m in body["links"].values():
                        edge_cost(m)
                    reports[name] = body
                    pending.pop(body["nonce"])
            except (ValueError, TypeError, KeyError, RecursionError, OSError):
                continue
        return reports


def probe_route(topo, path, token=b"", count=5):
    topo.path(path)
    require(type(count) is int and 1 <= count <= 32, "invalid route probe count")
    values = []
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("0.0.0.0", 0))
        sock.setblocking(False)
        for _ in range(count):
            nonce = secrets.token_hex(16)
            sock.sendto(packet(dict(type="route", nonce=nonce, path=path), topo, token), topo.nodes[path[0]])
            deadline, value = time.monotonic() + 4.2, None
            while time.monotonic() < deadline:
                if not select.select([sock], [], [], .02)[0]:
                    continue
                try:
                    raw, address = sock.recvfrom(MAX_PACKET + 1)
                    body = unpack(raw, topo, token)
                    if address == topo.nodes[path[0]] and body["type"] == "route_report" and body["nonce"] == nonce and body.get("path") == path:
                        value = body["rtt_ms"]
                        require(value is None or (type(value) in (int, float)
                                and math.isfinite(value) and value >= 0), "invalid route measurement")
                        break
                except (ValueError, TypeError, KeyError, RecursionError, OSError):
                    continue
            values.append(value)
            time.sleep(.025)
    return dict(path=path, **metrics(values))


def dot_report(report):
    primary = report["primary"]
    selected = set(zip(primary["path"], primary["path"][1:])) if primary else set()
    lines = ["digraph RME {", '  layout=circo; label="RME UDP overlay / measured RTT";']
    for edge in report["links"]:
        a, b = edge["source"], edge["target"]
        delay = edge["median_ms"]
        label = "timeout" if delay is None else f'{delay:.2f}ms / loss {edge["loss"]:.0%}'
        color = "red" if delay is None else "green" if (a, b) in selected else "gray"
        lines.append(f'  "{a}" -> "{b}" [label="{label}",color="{color}"];')
    for group in report["configured"]["weak_components"]:
        for node in group:
            lines.append(f'  "{node}";')
    return "\n".join(lines + ["}", ""])


def write_report(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    path.with_suffix(".dot").write_text(dot_report(value), encoding="utf-8")
    path.with_suffix(".svg").write_text(svg_report(value), encoding="utf-8")


def svg_report(report):
    """Standalone ring layout; green arrows are the selected application path."""
    nodes = sorted(n for group in report["configured"]["weak_components"] for n in group)
    positions = {n: (400 + 270 * math.cos(2 * math.pi * i / len(nodes) - math.pi / 2),
                     350 + 270 * math.sin(2 * math.pi * i / len(nodes) - math.pi / 2))
                 for i, n in enumerate(nodes)}
    primary = report["primary"]
    selected = set(zip(primary["path"], primary["path"][1:])) if primary else set()
    out = ['<svg xmlns="http://www.w3.org/2000/svg" width="800" height="730" viewBox="0 0 800 730">',
           '<rect width="800" height="730" fill="#101b2c"/>',
           '<defs><marker id="arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="5" markerHeight="5" orient="auto-start-reverse"><path d="M0 0 L10 5 L0 10z" fill="context-stroke"/></marker></defs>',
           '<g font-family="sans-serif" fill="#e2e8f0"><text x="25" y="30" font-size="20">RME network diagnostic / measured UDP round trips</text>',
           '<text x="25" y="55" font-size="13">Green: selected path. Red: failed probes. Ring layout: configured nodes.</text>']
    for edge in report["links"]:
        a, b = edge["source"], edge["target"]
        x, y = positions[a]
        u, v = positions[b]
        length = math.hypot(u - x, v - y)
        dx, dy = (u - x) / length, (v - y) / length
        x, y, u, v = x + 27 * dx - 5 * dy, y + 27 * dy + 5 * dx, u - 27 * dx - 5 * dy, v - 27 * dy + 5 * dx
        delay = edge["median_ms"]
        color = "#fb7185" if delay is None else "#34d399" if (a, b) in selected else "#64748b"
        label = "timeout" if delay is None else f'{delay:.1f}ms / {edge["loss"]:.0%}'
        out += [f'<path d="M{x:.1f} {y:.1f} L{u:.1f} {v:.1f}" stroke="{color}" stroke-width="2" marker-end="url(#arrow)"/>',
                f'<text x="{(.6*x+.4*u-10*dy):.1f}" y="{(.6*y+.4*v+10*dx):.1f}" fill="{color}" font-size="11">{label}</text>']
    for n, (x, y) in positions.items():
        color = "#7f1d1d" if n in report["missing_nodes"] else "#164e63"
        out += [f'<circle cx="{x:.1f}" cy="{y:.1f}" r="25" fill="{color}" stroke="#e2e8f0"/>',
                f'<text x="{x:.1f}" y="{y+6:.1f}" text-anchor="middle" font-size="18">{html.escape(n)}</text>']
    route = " -> ".join(primary["path"]) if primary else "unreachable"
    out += [f'<text x="25" y="695" font-size="16">Selected: {html.escape(route)}</text>', '</g></svg>']
    return "\n".join(out)


def run_demo(output):
    """Four real local UDP agents, slow A->B, optimal A->D->C, then failed B."""
    holders = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(4)]
    children = []
    try:
        for s in holders:
            s.bind(("127.0.0.1", 0))
        nodes = {n: ["127.0.0.1", s.getsockname()[1]] for n, s in zip("ABCD", holders)}
        edges = [[a, b] for a, b in zip("ABCD", "BCDA")]
        data = dict(nodes=nodes, edges=edges + [[b, a] for a, b in edges])
        topo = Topology(data)
        for s in holders:
            s.close()
        with tempfile.TemporaryDirectory(prefix="rme-net-") as temp:
            config = Path(temp) / "topology.json"
            config.write_text(json.dumps(data), encoding="utf-8")
            env = dict(os.environ, RME_NET_DIAG_TOKEN=secrets.token_hex(24))
            token = env["RME_NET_DIAG_TOKEN"].encode()
            for name in nodes:
                args = [sys.executable, str(Path(__file__).resolve()), "node", "--config", str(config), "--id", name, "--seconds", "45"]
                if name == "B":
                    args += ["--delay-ms", "35"]
                child = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env,
                                         creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                children.append(child)
                require(child.stdout.readline().startswith(b"READY "), "agent failed to start")
            report = analyze(topo, collect(topo, token), "A", "C")
            require(not report["missing_nodes"] and report["primary"]["path"] == ["A", "D", "C"], "demo path optimization failed")
            report["baseline_probe"] = probe_route(topo, ["A", "B", "C"], token)
            report["optimized_probe"] = probe_route(topo, report["primary"]["path"], token)
            require(report["optimized_probe"]["received"] == 5 and report["baseline_probe"]["received"] == 5, "route validation failed")
            require(report["optimized_probe"]["median_ms"] < report["baseline_probe"]["median_ms"], "measured path did not improve")
            # Only stop our own test child, representing a real node failure.
            children[1].terminate()
            children[1].wait(timeout=5)
            degraded = analyze(topo, collect(topo, token, count=3, timeout=.08), "A", "C")
            require(degraded["missing_nodes"] == ["B"] and degraded["primary"]["path"] == ["A", "D", "C"], "failure recovery failed")
            degraded["optimized_probe"] = probe_route(topo, degraded["primary"]["path"], token)
            require(degraded["optimized_probe"]["received"] == 5, "post-failure route probe failed")
            report["failure_test"] = degraded
            write_report(output, report)
            print(json.dumps({"report": str(output), "primary": report["primary"],
                              "baseline_ms": report["baseline_probe"]["median_ms"],
                              "optimized_ms": report["optimized_probe"]["median_ms"],
                              "failed_nodes": degraded["missing_nodes"]}, indent=2))
            return report
    finally:
        for s in holders:
            s.close()
        for child in children:
            if child.poll() is None:
                child.terminate()
            child.communicate(timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    init = sub.add_parser("init", help="generate ring, grid or toroidal-grid topology")
    init.add_argument("--layout", choices=("ring", "grid", "torus"), default="ring")
    init.add_argument("--nodes", type=int, default=4)
    init.add_argument("--columns", type=int, default=3)
    init.add_argument("--base-port", type=int, default=29770)
    init.add_argument("--address", default="127.0.0.1")
    init.add_argument("--output", required=True)
    node = sub.add_parser("node", help="run a configured UDP agent")
    node.add_argument("--config", required=True)
    node.add_argument("--id", required=True)
    node.add_argument("--seconds", type=float, default=3600)
    node.add_argument("--delay-ms", type=float, default=0, help="fault injection: delay forwarded diagnostic packets")
    node.add_argument("--drop-every", type=int, default=0, help="fault injection: drop every Nth outgoing diagnostic request")
    scan = sub.add_parser("scan", help="measure all configured directed links")
    scan.add_argument("--config", required=True)
    scan.add_argument("--source", required=True)
    scan.add_argument("--target", required=True)
    scan.add_argument("--samples", type=int, default=8)
    scan.add_argument("--timeout", type=float, default=.2)
    scan.add_argument("--baseline", help="verify an existing comma-separated path against the optimized path")
    scan.add_argument("--output", default="out/profiling/network/report.json")
    demo = sub.add_parser("demo", help="four local processes, slow-path optimization and node-failure test")
    demo.add_argument("--output", default="out/profiling/network/demo.json")
    args = parser.parse_args()
    try:
        if args.command == "init":
            data = make_topology(args.nodes, args.layout, args.columns, args.base_port, args.address)
            output = Path(args.output)
            require(not output.exists(), "config already exists; inspect/edit it instead of overwriting")
            output.parent.mkdir(parents=True, exist_ok=True)
            with output.open("x", encoding="utf-8") as f:
                f.write(json.dumps(data, indent=2) + "\n")
            print(f"Created {args.layout}: {args.nodes} nodes, {len(data['edges'])} directed links: {output}")
            return
        if args.command == "demo":
            run_demo(args.output)
            return
        topo = Topology.load(args.config)
        token = os.environ.get("RME_NET_DIAG_TOKEN", "").encode()
        if args.command == "node":
            require(math.isfinite(args.seconds) and 0 < args.seconds <= 86400, "invalid lifetime")
            agent = Node(topo, args.id, token, args.delay_ms, args.drop_every)
            try:
                print(f"READY {args.id} {topo.nodes[args.id]}", flush=True)
                deadline = time.monotonic() + args.seconds
                while time.monotonic() < deadline:
                    agent.step()
            finally:
                agent.close()
        else:
            require(args.source in topo.nodes and args.target in topo.nodes and args.source != args.target,
                    "source and target must be different configured nodes")
            report = analyze(topo, collect(topo, token, args.samples, args.timeout), args.source, args.target)
            if args.baseline:
                path = args.baseline.split(",")
                require(path[0] == args.source and path[-1] == args.target, "baseline endpoints differ")
                report["baseline_probe"] = probe_route(topo, path, token)
            if report["primary"]:
                report["optimized_probe"] = probe_route(topo, report["primary"]["path"], token)
            write_report(args.output, report)
            print(json.dumps({"primary": report["primary"], "alternate": report["alternate"],
                              "missing_nodes": report["missing_nodes"], "output": args.output}, indent=2))
    except (ValueError, KeyError, OSError) as error:
        parser.exit(2, f"network_diag: {error}\n")


if __name__ == "__main__":
    main()
