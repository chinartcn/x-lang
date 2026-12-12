# sql_registry.x - SQL API 与注册表 API 覆盖测试

from sql import open as sql_open
from registry import create_temp, open as reg_open

# ---- SQL：建表 / 插入 / 查询 / prepare+bind ----
db = sql_open(":memory:")
db.exec("create table t(name text, n int)")
db.exec("insert into t values('a', 1)")
db.exec("insert into t values('b', 2)")

rows = db.query("select name, n from t order by n")
assert len(rows) == 2
assert rows[0]["name"] == "a" and rows[0]["n"] == 1
assert rows[1]["name"] == "b" and rows[1]["n"] == 2

st = db.prepare("select n from t where name = ?")
st.bind(0, "b")
assert st.step() == True
assert st.column(0) == 2
assert st.row()["n"] == 2
assert st.step() == False
st.close()

st2 = db.prepare("insert into t values(?, ?)")
st2.bind(0, "c")
st2.bind(1, 3)
st2.step()
st2.close()
assert len(db.query("select 1 from t")) == 3
db.close()

# ---- 注册表：临时注册表 get/set/delete/keys/subkeys ----
r = reg_open(create_temp())
r.set("app\\cfg", "port", 8080)
r.set("app\\cfg", "name", "xen")
assert r.get("app\\cfg", "port") == 8080
assert r.get("app\\cfg", "name") == "xen"

r.set("app\\net", "host", "127.0.0.1")
ks = r.keys("app\\cfg")
assert "port" in ks and "name" in ks
sk = r.subkeys("app")
assert "cfg" in sk and "net" in sk

r.delete("app\\cfg", "port")
assert r.get("app\\cfg", "port") == None
r.remove("app\\net")
assert r.get("app\\net", "host") == None
r.close()

# ---- 注册表：global ----
g = reg_open("global")
g.set("xen_test", "k", 42)
assert g.get("xen_test", "k") == 42
g.delete("xen_test", "k")
g.close()

print("sql_registry PASSED")
