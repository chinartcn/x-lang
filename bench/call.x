def add(a, b):
    return a + b
def work(n):
    s = 0
    i = 0
    while i < n:
        s = add(s, i)
        i = i + 1
    return s
print(work(2000000))
