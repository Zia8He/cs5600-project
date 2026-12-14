# AI Reflections

## Sprint 2

### Zijuan He
During this sprint, I used AI tools such as ChatGPT to help with development tasks, understand technical concepts, and troubleshoot implementation issues. AI was particularly useful for brainstorming possible solutions, breaking down unfamiliar problems, and explaining code in a more understandable way. It helped me explore different approaches more quickly and reduced the time spent searching for basic technical information.

However, I also learned that AI-generated suggestions are not always correct or suitable for the project's requirements. Some suggestions may overlook existing code structure, dependencies, or specific implementation constraints. Using AI-generated code without checking it could introduce bugs or create additional debugging work. I found that AI works best as an assistant rather than a replacement for my own judgment. I still need to review the suggested code, test its behavior, and verify that it meets the team's requirements.

Overall, AI helped improve my development efficiency, but this sprint reinforced the importance of critical thinking, independent verification, and testing before accepting AI-generated solutions.

### Tyler Grozenski

For this sprint I used AI tools such as Claude primarily to quickly and efficiently discuss concepts found in the papers, blogs, and source code I reviewed. I found it particularly useful to discuss concepts while reading in an attempt to connect the information with my preexisting knowledge. Being able to ask questions and attempt to explain things in my own words helped me feel as though I was comprehending more. It was also very helpful to point to the most important parts of the text to understand.

I was careful not to use AI as a replacement for my own thinking or to write my summaries for me. This would be a lot faster, but the point of this assignment was to spend time in these texts to understand more of the state of the art for our chosen topic. AI did not always help, however. There were times that I found it was focusing too much on things that weren't as relevant to our research question. Because LLMs have a limited context window I found that they would sometimes get distracted or focus on the wrong things. It was important that I was there to steer the LLM to stay on track and stay within the scope of this project.

### Xinyi Jiang

I completed my assigned work independently and mainly used AI (like GPT and Claude) as a reference and review tool. When I encountered concepts or technical details that I was unsure about, I consulted both AI tools and course textbooks to improve my understanding and confirm my approach.

Rather than relying on AI to generate solutions, I worked through the tasks myself and used AI to clarify questions, explain unfamiliar concepts, and check my work for potential mistakes. I also asked AI to review my completed work and provide feedback on possible errors or areas for improvement.

I compared AI suggestions with the course materials and project requirements before making any changes. This helped me better understand the underlying concepts while maintaining responsibility for my own work. Overall, AI served as a supplementary learning and review resource rather than a replacement for independent problem-solving.

## Sprint 3

### Zijuan He

This sprint I used Claude mainly to speed up implementation and testing, while keeping the design decisions myself. The coordinator follows the architecture I designed in Sprints 1 and 2: separate worker processes, crash and hang detection, and a duplicate reply cache. I used Claude to help write parts of the code and to build small test programs, then compiled and ran everything myself on our Ubuntu VM.

Testing was where AI helped most. While reviewing my teammates' pull requests, targeted tests showed that fcntl locks do not serialize threads in our baseline, that a client disconnecting early could crash the whole server through SIGPIPE, and that sending the header and payload in two writes added about 40 ms to every request.

AI was also often wrong when it lacked context. It assumed our CREATE operation was missing because it had only seen an older version of the code, and I had to correct it. After resolving merge conflicts on GitHub, I compiled locally and found a duplicate octofs_create that the web editor had not flagged. I treat AI output as a draft that I verify and can explain line by line.

### Tyler Grozenski

This sprint I used our NEU Anthropic Claude subscription to speed up my code generation. I found it particularly useful before any code was written as a brainstorming tool. It was helpful to have something to bounce ideas off of while deciding my implementation. There are many ways to do things so I used AI tools to explore some of the tradeoffs for different approaches before I committed a lot of time to one way or doing things. For writing code it was useful to write function definitions myself first to sketch the system out. Then when I had claude generate a function I compared it with what I was envisioning in my head. I found that often what I was imagining wouldn't quite work so every prompt was an opportunity to refine our approach. I think that trying to overplan can end up with a very brittle end product, so I gave myself lots of room to adjust things while working. A particularly useful trait LLMs have is that they will always do what they are told. Something that would have been a lot of manual effort to redo before was less so, so I did my best to use this to avoid "hacky workarounds" and instead tried to fix things properly. The LLM doesn't get bored or tired so I used it as a resource to add refinements I might not want to take the time to type out myself.

### Xinyi Jiang

During Sprint 3, I used AI like Claude and GPT to assist with filesystem implementation, debugging, and performance benchmarking. AI helped me understand file locking and inode allocation, develop test cases, and automate concurrent benchmark experiments.

Based on feedback from my teammates, I improved the locking mechanism and fixed an inode allocation issue. I also used AI to assist with throughput and latency analysis and generate performance graphs.

However, AI suggestions were not always consistent with the project requirements, particularly regarding raw data storage. 
For example, AI initially suggested committing only the benchmark summaries and figures to avoid storing large raw CSV files in GitHub. However, the Sprint 3 requirements explicitly required raw trial data, so I corrected this by adding all 150 raw benchmark CSV files under `benchmarks/trials/`. As a result, I reviewed the suggestions, tested the code on our Ubuntu VM, and verified the experimental results. This sprint reinforced the importance of independent judgment, thorough testing, and careful verification when using AI for software development.

## Cumulative AI Reflection

### Xinyi Jiang

Throughout the four sprints of the OctoFS project, I used ChatGPT and Claude to support technical learning, software development, testing, and documentation.

During Sprint 1, I used AI to explore research ideas, understand filesystem concepts, and evaluate potential system designs.

During Sprint 2, AI helped me understand technical literature, clarify unfamiliar concepts, and review my work. I compared AI suggestions with course materials and project requirements before making decisions.

During Sprint 3, AI assisted with filesystem implementation, debugging, concurrency testing, and performance benchmarking. It also helped automate experiments and generate performance graphs. However, AI initially suggested committing only benchmark summaries and figures instead of raw CSV files. This conflicted with the project requirements. After receiving teammate feedback, I corrected this by committing all 150 raw benchmark CSV files. I also verified implementation changes through testing on Ubuntu.

During Sprint 4, I used AI to revise the Related Work, System Design, and Conclusion sections of our final paper. I reviewed technical descriptions and experimental results to ensure accuracy. For example, I reported the average recovery time of 0.83 ms rather than claiming that every recovery completed within 1 ms.

Overall, AI improved my efficiency and technical understanding throughout the project. However, this experience reinforced the importance of independent judgment, teammate feedback, and thorough verification. AI should serve as a supportive tool rather than a replacement for critical thinking and independent problem-solving.

### Tyler Grozenski

During the literature review, I used Claude to discuss the papers and source code I was reading, explaining concepts back in my own words and steering the model back when it drifted from the research question. In Sprint 3, before writing my parts of the code (the server skeleton, the baseline's FIFO queue, and the benchmark client), I used Claude to explore the tradeoffs between approaches. I wrote the function signatures myself, had Claude generate the bodies, and compared each result with my plan, revising the plan when the generated code showed it would not work. 

In Sprint 4 I used claude to discuss and analyze sections from the raw trial CSVs. Claude was particularly useful for writing matplotlib code for generating figures with more precision and detail than would have been possible if writing all of the code by hand. It was also very valuable as a review tool since it could be used as a second set of eyes to go through the contents and flag things that looked incorrect. For example, splitting the trial CSVs back into per-client windows showed that the baseline never served more than four clients at once, which changed how our paper explains the concurrency results. 

AI also created problems that I had to work through. In Sprint 2, the model's limited context meant it sometimes drifted toward topics outside our research question, so I kept redirecting it to the parts that mattered. In Sprint 4, the first figures Claude generated had overlapping labels and a cut-off axis label, which I only caught by rendering them and looking at the output. Its first draft of the paper sections pushed the paper past the six-page limit, so I had it cut repeated sentences until it fit. It also added itself as a co-author on my commits, so I redid them without it. I replaced its draft of this reflection with my own wording. Across all four sprints, it was important that I was there to steer Claude and check what it produced, because it lost focus when it lacked context about our project.

### Zijuan He

Over four sprints my use of AI tools evolved from exploration to targeted collaboration. In Sprint 1, I relied on ChatGPT, Claude mainly to understand unfamiliar systems concepts, using it as an interactive reading companion while studying NFS, GlusterFS, and the papers that would become our bibliography. The interaction was broad and open-ended, and I had to steer the model frequently because it tended to focus on tangential details rather than what mattered for our research question.

By Sprint 2, I shifted to using Claude as my primary tool. The annotated bibliography required reading twelve sources carefully, and I found that explaining what I read back to the model, then asking it to challenge my interpretation, helped me internalize the material faster than reading alone. This is where I discovered the Octopus paper by Lu et al. and realized our hypothesis needed rewriting, a process that the AI accelerated but did not replace.

Sprint 3 was the most code-intensive sprint, and AI became a development accelerator. I designed the coordinator architecture myself, based on what I had learned from Gray and the Linux nfsd cache, then used Claude to generate code for specific functions. The key lesson was context: when the model had access to the relevant header files and understood the current state of the codebase, its output was useful and often close to correct. When it did not, it generated plausible but wrong code, such as assuming a CREATE operation that did not yet exist. I learned to always provide the current code as context and to compile and test immediately.

In Sprint 4, I used AI primarily for writing. Restructuring the paper from a preliminary draft into a complete IEEE submission involved moving sections, rewriting the Abstract with actual numbers, and drafting the Discussion and Conclusion. Claude was effective here because the data and architecture were already well-defined, so the writing task was constrained enough for the model to contribute meaningfully.

Looking back, the most important thing I learned is that AI tools amplify whatever understanding you already have. When I understood the system well, AI made me faster. When I did not, it made me confident about things that turned out to be wrong. The critical skill is knowing which situation you are in.
