"""Topology mathematics, hostile packets, and real four-process UDP diagnostics."""
import json
import math
import random
import socket
import tempfile
import threading
import time
import unittest
from pathlib import Path

import network_diag as nd


def ring():
    return nd.Topology(dict(nodes={n: ["127.0.0.1", 19000 + i] for i, n in enumerate("ABCD")},
                            edges=[[a, b] for a, b in zip("ABCD", "BCDA")]
                            + [[b, a] for a, b in zip("ABCD", "BCDA")]))


class Tests(unittest.TestCase):
    def test_ring_grid_and_torus_generators(self):
        for layout, edges, rank in (("ring", 18, 1), ("grid", 24, 4), ("torus", 36, 10)):
            topo = nd.Topology(nd.make_topology(9, layout, 3))
            self.assertEqual(len(topo.edges), edges)
            self.assertEqual(nd.topology_stats(topo.nodes, topo.edges)["weak_cycle_rank"], rank)
        with self.assertRaises(ValueError):
            nd.make_topology(8, "torus", 3)
        with self.assertRaises(ValueError):
            nd.make_topology(32, base_port=65520)
    def test_topology_and_path_validation(self):
        topo = ring()
        self.assertEqual(topo.path(["A", "B", "C"]), ["A", "B", "C"])
        for path in ([], ["A"], ["A", "B", "A"], ["A", "C"], ["A", "Z"]):
            with self.assertRaises(ValueError):
                topo.path(path)
        for address in (["0.0.0.0", 1], ["224.0.0.1", 1], ["127.0.0.1", 0], ["127.0.0.1", True]):
            with self.assertRaises(ValueError):
                nd.Topology(dict(nodes={"A": address, "B": ["127.0.0.1", 9]}, edges=[]))

    def test_topological_invariants(self):
        topo = ring()
        stats = nd.topology_stats(topo.nodes, topo.edges)
        self.assertEqual(stats["weak_cycle_rank"], 1)
        self.assertEqual(stats["weak_bridges"], [])
        self.assertEqual(stats["weak_articulation_nodes"], [])
        self.assertEqual(len(stats["strong_components"]), 1)
        chain = nd.topology_stats("ABCD", [("A", "B"), ("B", "C")])
        self.assertEqual(chain["weak_cycle_rank"], 0)
        self.assertEqual(chain["weak_articulation_nodes"], ["B"])
        self.assertEqual(chain["weak_bridges"], [["A", "B"], ["B", "C"]])
        self.assertEqual(len(chain["strong_components"]), 4)
        # A weak cycle need not be a directed cycle.
        dag = nd.topology_stats("ABC", [("A", "B"), ("B", "C"), ("A", "C")])
        self.assertEqual(dag["weak_cycle_rank"], 1)
        self.assertEqual(len(dag["strong_components"]), 3)

    def test_dijkstra_against_independent_bellman_ford(self):
        rng = random.Random(731)
        for _ in range(100):
            nodes = list("ABCDEFGH")
            costs = {(a, b): rng.uniform(.01, 100) for a in nodes for b in nodes
                     if a != b and rng.random() < .25}
            source, target = "A", "H"
            distances = {n: math.inf for n in nodes}
            distances[source] = 0
            for _ in range(len(nodes) - 1):
                for (a, b), w in costs.items():
                    distances[b] = min(distances[b], distances[a] + w)
            result = nd.shortest_path(nodes, costs, source, target)
            if math.isinf(distances[target]):
                self.assertIsNone(result)
            else:
                self.assertAlmostEqual(result["score_ms"], distances[target])
                self.assertEqual(len(result["path"]), len(set(result["path"])))

    def test_metrics_and_alternate(self):
        m = nd.metrics([1, None, 3, 2])
        self.assertEqual(m["loss"], .25)
        self.assertEqual(m["median_ms"], 2)
        self.assertEqual(m["p95_ms"], 3)
        self.assertEqual(m["jitter_ms"], 1.5)
        self.assertEqual(nd.edge_cost(m), 67.5)
        self.assertTrue(math.isinf(nd.edge_cost(nd.metrics([None]))))
        topo = ring()
        reports = {a: dict(links={b: nd.metrics([1]) for u, b in topo.edges if u == a}) for a in topo.nodes}
        result = nd.analyze(topo, reports, "A", "C")
        self.assertEqual(result["primary"]["path"], ["A", "B", "C"])
        self.assertEqual(result["alternate"]["path"], ["A", "D", "C"])
        missing = nd.analyze(topo, {}, "A", "C")
        self.assertIsNone(missing["primary"])
        self.assertEqual(missing["missing_nodes"], list("ABCD"))
        json.dumps(missing, allow_nan=False)

    def test_authentication_protocol_and_fingerprint(self):
        topo = ring()
        message = dict(type="ping", nonce="1" * 32, source="A")
        raw = nd.packet(message, topo, b"test-token")
        self.assertEqual(nd.unpack(raw, topo, b"test-token")["source"], "A")
        with self.assertRaises(ValueError):
            nd.unpack(raw, topo, b"wrong-key")
        tampered = json.loads(raw)
        tampered["body"]["source"] = "B"
        with self.assertRaises(ValueError):
            nd.unpack(json.dumps(tampered).encode(), topo, b"test-token")
        changed = ring()
        changed.fingerprint = "different-topology"
        with self.assertRaises(ValueError):
            nd.unpack(raw, changed, b"test-token")

    def test_invalid_packets_do_not_kill_agent(self):
        sockets = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(2)]
        try:
            for s in sockets:
                s.bind(("127.0.0.1", 0))
            topo = nd.Topology(dict(nodes={n: ["127.0.0.1", s.getsockname()[1]]
                                           for n, s in zip("AB", sockets)}, edges=[["A", "B"]]))
        finally:
            for s in sockets:
                s.close()
        agent = nd.Node(topo, "A")
        self.addCleanup(agent.close)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            for raw in (b"not-json", b"[]", b"{}", b"{" * 2000,
                        b'{"body":' + b"[" * 1500 + b"0" + b"]" * 1500 + b"}"):
                sender.sendto(raw, topo.nodes["A"])
                agent.step(.02)
        # Repeated node/invalid hop index is rejected before forwarding.
        for body in (dict(type="route", nonce="0" * 32, path=["A", "B", "A"]),
                     dict(type="hop", nonce="0" * 32, path=["A", "B"], index=-1, direction=1)):
            with self.assertRaises(ValueError):
                agent.handle(body, topo.nodes["B"])
        self.assertFalse(agent.routes)

    def test_drop_and_stale_probe_timeout(self):
        holders = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(2)]
        for s in holders:
            s.bind(("127.0.0.1", 0))
        topo = nd.Topology(dict(nodes={n: ["127.0.0.1", s.getsockname()[1]] for n, s in zip("AB", holders)},
                                edges=[["A", "B"], ["B", "A"]]))
        for s in holders:
            s.close()
        agents = [nd.Node(topo, "A", drop_every=1), nd.Node(topo, "B")]
        stop = threading.Event()
        errors = []
        def worker(agent):
            try:
                while not stop.is_set():
                    agent.step(.002)
            except Exception as e:
                errors.append(e)
        threads = [threading.Thread(target=worker, args=(a,), daemon=True) for a in agents]
        try:
            for thread in threads:
                thread.start()
            reports = nd.collect(topo, count=3, timeout=.04)
            self.assertEqual(reports["A"]["links"]["B"]["loss"], 1)
            self.assertEqual(reports["B"]["links"]["A"]["loss"], 0)
            self.assertEqual(reports["A"]["links"]["B"]["sent"], 3)
        finally:
            stop.set()
            for thread in threads:
                thread.join(2)
            for agent in agents:
                agent.close()
        self.assertFalse(errors)

    def test_four_process_ring_route_and_failure(self):
        with tempfile.TemporaryDirectory(prefix="rme-net-test-") as temp:
            output = Path(temp) / "report.json"
            report = nd.run_demo(output)
            self.assertTrue(output.exists())
            self.assertTrue(output.with_suffix(".dot").exists())
            self.assertTrue(output.with_suffix(".svg").exists())
            self.assertEqual(report["primary"]["path"], ["A", "D", "C"])
            self.assertEqual(report["failure_test"]["observed"]["weak_articulation_nodes"], ["D"])


if __name__ == "__main__":
    unittest.main()
