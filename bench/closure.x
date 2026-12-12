def outer():
    a = 0
    def inner():
        nonlocal a
        a = a + 1
        return a
    return inner
def work(n):
    c = outer()
    i = 0
    while i < n:
        c()
        i = i + 1
    return c()
print(work(200000))
