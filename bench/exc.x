def work(n):
    k = 0
    i = 0
    while i < n:
        try:
            raise ValueError("x")
        except ValueError:
            k = k + 1
        i = i + 1
    return k
print(work(100000))
