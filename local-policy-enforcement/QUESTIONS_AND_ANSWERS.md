# Week 10 — Day 5: Questions and Answers

### Luis Angel De La Cruz Ascencio

**1. Why can a gateway reject a request locally while an upstream authorization remains necessary for allowed requests?**

The gateway might reject those some transactions after not passing the local policies, such as the amount, the BIN and the merchant. But passing them doesn't guarrante the authorization for them. They still have to pass the account validation, available funds and some other rules.

**2. Explain how backpressure differs from a transaction policy check.**

Backpressure is the one that controls data when the system receives more data than it can support, and a transaction policy check business rules to if a transaction should be forwarded or rejected. Backpressure takes care of system resources, and policy checks enforce business requirements.

**3. Why should policy evaluation return an explicit result and reason instead of mixing database writes into every rule?**

Because an explicit result separates the policy evaluation from the percistence and routing, making the code easier to understand, mantain and test. It also allows the gateway to apply the rules and making the decision without the database.

**4. What is the risk of treating an SQL lookup failure as “merchant not registered”?**

An SQL failure doesn't mean that the merchant is unauthorized. The database could be the one that is unavailable, so treating this technical failure as a business rejection could decline valid transactions and give wrong information.

**5. Why is a monotonic clock preferable to wall-clock time when measuring gateway latency?**

Because a monotonic clock is not affected by changes to the system clock, which makes it perfect for measuring transaction latency and managing timeouts.